//! AppImage (type 2) icons: the squashfs image starts right after the ELF
//! runtime's section header table, and its root holds `.DirIcon`, normally a
//! symlink to the application's PNG or SVG icon.

use crate::image::RgbaImage;
use crate::squashfs::{Inode, Squashfs};
use crate::{Error, Result, read_exact_at, u16_at, u32_at, u64_at};
use std::io::{Read, Seek, Write};
use std::process::{Command, Stdio};

const MAX_SYMLINK_HOPS: usize = 8;

pub(crate) fn squashfs_offset<R: Read + Seek>(reader: &mut R) -> Result<u64> {
    let header = read_exact_at(reader, 0, 64)?;
    if &header[..4] != b"\x7fELF" || header[5] != 1 {
        return Err(Error::Unsupported);
    }
    let offset = match header[4] {
        // ELF32
        1 => {
            u32_at(&header, 0x20)? as u64
                + u16_at(&header, 0x2e)? as u64 * u16_at(&header, 0x30)? as u64
        }
        // ELF64
        2 => u64_at(&header, 0x28)? + u16_at(&header, 0x3a)? as u64 * u16_at(&header, 0x3c)? as u64,
        _ => return Err(Error::Unsupported),
    };
    let magic = read_exact_at(reader, offset, 4).map_err(|_| Error::Unsupported)?;
    if magic != b"hsqs" {
        return Err(Error::Unsupported);
    }
    Ok(offset)
}

fn split_path(path: &[u8]) -> impl DoubleEndedIterator<Item = &[u8]> {
    path.split(|&b| b == b'/')
        .filter(|part| !part.is_empty() && *part != b".")
}

/// Resolve `path` from the root, following symlinks inside the image.
fn resolve<R: Read + Seek>(fs: &mut Squashfs<'_, R>, path: &[u8]) -> Result<Inode> {
    let mut pending: Vec<Vec<u8>> = split_path(path).map(<[u8]>::to_vec).rev().collect();
    let mut stack: Vec<Inode> = vec![fs.root()?];
    let mut hops = 0;
    while let Some(part) = pending.pop() {
        if part.as_slice() == b".." {
            if stack.len() > 1 {
                stack.pop();
            }
            continue;
        }
        let directory = stack.last().ok_or(Error::NoIcon)?;
        let reference = fs.lookup(directory, &part)?.ok_or(Error::NoIcon)?;
        match fs.inode(reference)? {
            Inode::Symlink(target) => {
                hops += 1;
                if hops > MAX_SYMLINK_HOPS {
                    return Err(Error::Malformed("AppImage symlink loop"));
                }
                if target.starts_with(b"/") {
                    stack.truncate(1);
                }
                pending.extend(split_path(&target).map(<[u8]>::to_vec).rev());
            }
            inode => stack.push(inode),
        }
    }
    stack.pop().ok_or(Error::NoIcon)
}

fn is_svg(bytes: &[u8]) -> bool {
    let head = &bytes[..bytes.len().min(512)];
    let text = String::from_utf8_lossy(head);
    text.contains("<svg") || text.trim_start().starts_with("<?xml")
}

fn rasterize_svg(svg: &[u8], size: u32) -> Result<RgbaImage> {
    let size = size.to_string();
    let mut child = Command::new("rsvg-convert")
        .args(["--keep-aspect-ratio", "-w", &size, "-h", &size, "-f", "png"])
        .stdin(Stdio::piped())
        .stdout(Stdio::piped())
        .stderr(Stdio::null())
        .spawn()
        .map_err(|_| Error::NoIcon)?;
    let mut stdin = child.stdin.take().ok_or(Error::NoIcon)?;
    let svg = svg.to_vec();
    let writer = std::thread::spawn(move || stdin.write_all(&svg));
    let output = child.wait_with_output()?;
    let _ = writer.join();
    if !output.status.success() {
        return Err(Error::NoIcon);
    }
    RgbaImage::decode_png(&output.stdout)
}

fn decode(bytes: &[u8], size: u32) -> Result<RgbaImage> {
    if RgbaImage::is_png(bytes) {
        RgbaImage::decode_png(bytes)
    } else if is_svg(bytes) {
        rasterize_svg(bytes, size)
    } else {
        Err(Error::NoIcon)
    }
}

pub(crate) fn extract_icon<R: Read + Seek>(reader: &mut R, size: u32) -> Result<RgbaImage> {
    let offset = squashfs_offset(reader)?;
    let mut fs = Squashfs::open(reader, offset)?;
    if let Ok(inode @ Inode::File { .. }) = resolve(&mut fs, b".DirIcon") {
        if let Ok(image) = fs.read_file(&inode).and_then(|bytes| decode(&bytes, size)) {
            return Ok(image);
        }
    }
    // No usable .DirIcon: fall back to a PNG or SVG in the image root.
    let root = fs.root()?;
    let mut candidates: Vec<(Vec<u8>, u64)> = fs
        .entries(&root)?
        .into_iter()
        .filter(|(name, _)| name.ends_with(b".png") || name.ends_with(b".svg"))
        .collect();
    candidates.sort_by_key(|(name, _)| !name.ends_with(b".png"));
    for (name, _) in candidates {
        if let Ok(inode @ Inode::File { .. }) = resolve(&mut fs, &name) {
            if let Ok(image) = fs.read_file(&inode).and_then(|bytes| decode(&bytes, size)) {
                return Ok(image);
            }
        }
    }
    Err(Error::NoIcon)
}
