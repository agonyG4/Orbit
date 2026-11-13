//! Minimal RGBA raster: PNG and Windows DIB decoding, downscaling, PNG output.

use crate::{Error, Result, u16_at, u32_at};
use std::fs::File;
use std::io::{self, BufWriter};
use std::path::Path;

const PNG_SIGNATURE: &[u8] = b"\x89PNG\r\n\x1a\n";
const MAX_EDGE: u32 = 4096;

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct RgbaImage {
    pub width: u32,
    pub height: u32,
    /// Straight (non-premultiplied) RGBA, row-major, top row first.
    pub pixels: Vec<u8>,
}

impl RgbaImage {
    pub(crate) fn is_png(bytes: &[u8]) -> bool {
        bytes.starts_with(PNG_SIGNATURE)
    }

    pub(crate) fn decode_png(bytes: &[u8]) -> Result<Self> {
        let mut decoder = png::Decoder::new(io::Cursor::new(bytes));
        decoder.set_transformations(png::Transformations::normalize_to_color8());
        let mut reader = decoder
            .read_info()
            .map_err(|_| Error::Malformed("invalid PNG"))?;
        let (width, height) = {
            let info = reader.info();
            (info.width, info.height)
        };
        if width == 0 || height == 0 || width > MAX_EDGE || height > MAX_EDGE {
            return Err(Error::Malformed("PNG size out of range"));
        }
        let mut buffer = vec![
            0;
            reader
                .output_buffer_size()
                .ok_or(Error::Malformed("PNG too large"))?
        ];
        let frame = reader
            .next_frame(&mut buffer)
            .map_err(|_| Error::Malformed("invalid PNG data"))?;
        let data = &buffer[..frame.buffer_size()];
        let pixel_count = (width * height) as usize;
        let pixels = match frame.color_type {
            png::ColorType::Rgba => data[..pixel_count * 4].to_vec(),
            png::ColorType::Rgb => data[..pixel_count * 3]
                .chunks_exact(3)
                .flat_map(|p| [p[0], p[1], p[2], 255])
                .collect(),
            png::ColorType::GrayscaleAlpha => data[..pixel_count * 2]
                .chunks_exact(2)
                .flat_map(|p| [p[0], p[0], p[0], p[1]])
                .collect(),
            png::ColorType::Grayscale => data[..pixel_count]
                .iter()
                .flat_map(|&g| [g, g, g, 255])
                .collect(),
            png::ColorType::Indexed => return Err(Error::Malformed("unexpanded palette PNG")),
        };
        Ok(Self {
            width,
            height,
            pixels,
        })
    }

    /// Decode an icon resource: either an embedded PNG or a DIB whose height
    /// counts both the colour (XOR) bitmap and the 1-bit transparency mask.
    pub(crate) fn decode_icon_resource(bytes: &[u8]) -> Result<Self> {
        if Self::is_png(bytes) {
            return Self::decode_png(bytes);
        }
        let header_size = u32_at(bytes, 0)? as usize;
        if header_size < 40 || header_size > bytes.len() {
            return Err(Error::Malformed("invalid DIB header"));
        }
        let width = u32_at(bytes, 4)? as i32;
        let double_height = u32_at(bytes, 8)? as i32;
        let bit_count = u16_at(bytes, 14)?;
        let compression = u32_at(bytes, 16)?;
        let colors_used = u32_at(bytes, 32)?;
        if width <= 0 || double_height == 0 {
            return Err(Error::Malformed("invalid DIB size"));
        }
        let width = width as u32;
        let height = double_height.unsigned_abs() / 2;
        if height == 0 || width > 1024 || height > 1024 {
            return Err(Error::Malformed("DIB size out of range"));
        }
        // BI_RGB, or BI_BITFIELDS with the standard 32-bit BGRA layout.
        if compression != 0 && !(compression == 3 && bit_count == 32) {
            return Err(Error::Malformed("compressed DIB"));
        }
        let palette_len = match bit_count {
            1 | 4 | 8 => {
                if colors_used == 0 {
                    1usize << bit_count
                } else {
                    colors_used.min(256) as usize
                }
            }
            24 | 32 => 0,
            _ => return Err(Error::Malformed("unsupported DIB depth")),
        };
        let masks_len = if compression == 3 && header_size == 40 {
            12
        } else {
            0
        };
        let palette_start = header_size + masks_len;
        let palette = bytes
            .get(palette_start..palette_start + palette_len * 4)
            .ok_or(Error::Malformed("truncated DIB palette"))?;
        let color_start = palette_start + palette_len * 4;
        let color_stride = ((width as usize * bit_count as usize + 31) / 32) * 4;
        let mask_stride = ((width as usize + 31) / 32) * 4;
        let color_len = color_stride * height as usize;
        let color = bytes
            .get(color_start..color_start + color_len)
            .ok_or(Error::Malformed("truncated DIB bitmap"))?;
        // Some 32-bit icons omit the mask; treat a missing mask as opaque.
        let mask = bytes
            .get(color_start + color_len..color_start + color_len + mask_stride * height as usize);

        let mut pixels = vec![0u8; (width * height * 4) as usize];
        let mut any_alpha = false;
        for y in 0..height as usize {
            // Bottom-up rows.
            let row = &color[(height as usize - 1 - y) * color_stride..][..color_stride];
            for x in 0..width as usize {
                let (b, g, r, a) = match bit_count {
                    32 => (row[x * 4], row[x * 4 + 1], row[x * 4 + 2], row[x * 4 + 3]),
                    24 => (row[x * 3], row[x * 3 + 1], row[x * 3 + 2], 255),
                    _ => {
                        let bits = bit_count as usize;
                        let bit_offset = x * bits;
                        let byte = row[bit_offset / 8];
                        let shift = 8 - bits - (bit_offset % 8);
                        let index = ((byte >> shift) as usize) & ((1 << bits) - 1);
                        let entry = palette
                            .get(index * 4..index * 4 + 4)
                            .unwrap_or(&[0, 0, 0, 0]);
                        (entry[0], entry[1], entry[2], 255)
                    }
                };
                if bit_count == 32 && a != 0 {
                    any_alpha = true;
                }
                let out = &mut pixels[(y * width as usize + x) * 4..][..4];
                out.copy_from_slice(&[r, g, b, a]);
            }
        }
        // Without real alpha the AND mask decides transparency.
        if bit_count != 32 || !any_alpha {
            for y in 0..height as usize {
                for x in 0..width as usize {
                    let transparent = mask.is_some_and(|mask| {
                        let row = &mask[(height as usize - 1 - y) * mask_stride..][..mask_stride];
                        row[x / 8] & (0x80 >> (x % 8)) != 0
                    });
                    pixels[(y * width as usize + x) * 4 + 3] = if transparent { 0 } else { 255 };
                }
            }
        }
        Ok(Self {
            width,
            height,
            pixels,
        })
    }

    /// Downscale (never upscale) to fit within `size`×`size`, preserving the
    /// aspect ratio. Uses alpha-weighted area averaging.
    pub fn fit_within(self, size: u32) -> Self {
        if self.width <= size && self.height <= size {
            return self;
        }
        let scale = size as f64 / self.width.max(self.height) as f64;
        let out_w = ((self.width as f64 * scale).round() as u32).max(1);
        let out_h = ((self.height as f64 * scale).round() as u32).max(1);
        let mut pixels = vec![0u8; (out_w * out_h * 4) as usize];
        let x_ratio = self.width as f64 / out_w as f64;
        let y_ratio = self.height as f64 / out_h as f64;
        for oy in 0..out_h {
            let y0 = oy as f64 * y_ratio;
            let y1 = y0 + y_ratio;
            for ox in 0..out_w {
                let x0 = ox as f64 * x_ratio;
                let x1 = x0 + x_ratio;
                let mut acc = [0f64; 4];
                let mut total = 0f64;
                let mut sy = y0.floor() as u32;
                while (sy as f64) < y1 && sy < self.height {
                    let wy = (y1.min(sy as f64 + 1.0) - y0.max(sy as f64)).max(0.0);
                    let mut sx = x0.floor() as u32;
                    while (sx as f64) < x1 && sx < self.width {
                        let wx = (x1.min(sx as f64 + 1.0) - x0.max(sx as f64)).max(0.0);
                        let w = wx * wy;
                        let p = &self.pixels[((sy * self.width + sx) * 4) as usize..][..4];
                        let a = p[3] as f64 / 255.0;
                        acc[0] += p[0] as f64 * a * w;
                        acc[1] += p[1] as f64 * a * w;
                        acc[2] += p[2] as f64 * a * w;
                        acc[3] += a * w;
                        total += w;
                        sx += 1;
                    }
                    sy += 1;
                }
                let out = &mut pixels[((oy * out_w + ox) * 4) as usize..][..4];
                if acc[3] > 0.0 {
                    out[0] = (acc[0] / acc[3]).round().clamp(0.0, 255.0) as u8;
                    out[1] = (acc[1] / acc[3]).round().clamp(0.0, 255.0) as u8;
                    out[2] = (acc[2] / acc[3]).round().clamp(0.0, 255.0) as u8;
                    out[3] = (acc[3] / total * 255.0).round().clamp(0.0, 255.0) as u8;
                }
            }
        }
        Self {
            width: out_w,
            height: out_h,
            pixels,
        }
    }

    pub fn write_png(&self, output: &Path) -> io::Result<()> {
        let file = File::create(output)?;
        let mut encoder = png::Encoder::new(BufWriter::new(file), self.width, self.height);
        encoder.set_color(png::ColorType::Rgba);
        encoder.set_depth(png::BitDepth::Eight);
        let mut writer = encoder.write_header().map_err(io::Error::other)?;
        writer
            .write_image_data(&self.pixels)
            .map_err(io::Error::other)?;
        writer.finish().map_err(io::Error::other)
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn dib_32(width: u32, height: u32, bgra: [u8; 4], mask_bit: bool) -> Vec<u8> {
        let mut bytes = Vec::new();
        bytes.extend(40u32.to_le_bytes());
        bytes.extend(width.to_le_bytes());
        bytes.extend((height * 2).to_le_bytes());
        bytes.extend(1u16.to_le_bytes());
        bytes.extend(32u16.to_le_bytes());
        bytes.extend([0u8; 24]);
        for _ in 0..width * height {
            bytes.extend(bgra);
        }
        let mask_stride = width.div_ceil(32) * 4;
        bytes.extend(vec![
            if mask_bit { 0xff } else { 0 };
            (mask_stride * height) as usize
        ]);
        bytes
    }

    #[test]
    fn decodes_32_bit_dib_with_alpha() {
        let image =
            RgbaImage::decode_icon_resource(&dib_32(4, 4, [10, 20, 30, 128], false)).unwrap();
        assert_eq!((image.width, image.height), (4, 4));
        assert_eq!(&image.pixels[..4], &[30, 20, 10, 128]);
    }

    #[test]
    fn zero_alpha_32_bit_dib_uses_and_mask() {
        let opaque = RgbaImage::decode_icon_resource(&dib_32(2, 2, [1, 2, 3, 0], false)).unwrap();
        assert_eq!(opaque.pixels[3], 255);
        let hidden = RgbaImage::decode_icon_resource(&dib_32(2, 2, [1, 2, 3, 0], true)).unwrap();
        assert_eq!(hidden.pixels[3], 0);
    }

    #[test]
    fn fit_within_downscales_and_keeps_small_images() {
        let image = RgbaImage {
            width: 4,
            height: 2,
            pixels: [255, 0, 0, 255].repeat(8),
        };
        let small = image.clone().fit_within(8);
        assert_eq!(small, image);
        let scaled = image.fit_within(2);
        assert_eq!((scaled.width, scaled.height), (2, 1));
        assert_eq!(&scaled.pixels[..4], &[255, 0, 0, 255]);
    }
}
