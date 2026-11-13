//! Embedded icons of executables that carry their own artwork.
//!
//! Windows PE files (`.exe`, `.dll`) keep icons in their resource section and
//! AppImages keep a `.DirIcon` inside the squashfs appended to their ELF
//! runtime. Both are read as plain data: nothing is executed or mounted.

mod appimage;
mod image;
mod pe;
mod squashfs;

use std::fs::File;
use std::io::{self, Read, Seek, SeekFrom};
use std::path::Path;

pub use image::RgbaImage;

/// Upper bound on any file this crate reads into memory at once.
pub(crate) const MAX_READ_BYTES: u64 = 64 * 1024 * 1024;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum FileIconKind {
    WindowsExecutable,
    AppImage,
}

#[derive(Debug)]
pub enum Error {
    Io(io::Error),
    /// The file is not a format this crate understands.
    Unsupported,
    /// The format is understood but the file carries no icon.
    NoIcon,
    /// The file claims a supported format but its structure is invalid.
    Malformed(&'static str),
}

impl std::fmt::Display for Error {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            Self::Io(error) => write!(f, "{error}"),
            Self::Unsupported => f.write_str("unsupported file format"),
            Self::NoIcon => f.write_str("file has no embedded icon"),
            Self::Malformed(what) => write!(f, "malformed file: {what}"),
        }
    }
}

impl std::error::Error for Error {}

impl From<io::Error> for Error {
    fn from(error: io::Error) -> Self {
        Self::Io(error)
    }
}

pub type Result<T> = std::result::Result<T, Error>;

/// Identify a file by its content, not its name.
pub fn detect(path: &Path) -> Result<FileIconKind> {
    let mut file = File::open(path)?;
    let mut magic = [0u8; 16];
    let read = read_up_to(&mut file, &mut magic)?;
    let magic = &magic[..read];
    if magic.starts_with(b"MZ") {
        return Ok(FileIconKind::WindowsExecutable);
    }
    // AppImage type 2: ELF with "AI\x02" at offset 8.
    if magic.len() >= 11 && magic.starts_with(b"\x7fELF") && &magic[8..11] == b"AI\x02" {
        return Ok(FileIconKind::AppImage);
    }
    if magic.starts_with(b"\x7fELF") && appimage::squashfs_offset(&mut file).is_ok() {
        return Ok(FileIconKind::AppImage);
    }
    Err(Error::Unsupported)
}

/// Extract the file's icon, choosing the source image closest to `size`
/// and scaling it down to fit within `size`×`size`.
pub fn extract_icon(path: &Path, size: u32) -> Result<RgbaImage> {
    let size = size.clamp(16, 1024);
    let image = match detect(path)? {
        FileIconKind::WindowsExecutable => pe::extract_icon(&mut File::open(path)?, size)?,
        FileIconKind::AppImage => appimage::extract_icon(&mut File::open(path)?, size)?,
    };
    Ok(image.fit_within(size))
}

/// Extract the icon and write it as a PNG, as a freedesktop thumbnailer does.
pub fn write_icon_png(path: &Path, size: u32, output: &Path) -> Result<()> {
    let image = extract_icon(path, size)?;
    image.write_png(output)?;
    Ok(())
}

fn read_up_to(reader: &mut impl Read, buffer: &mut [u8]) -> io::Result<usize> {
    let mut filled = 0;
    while filled < buffer.len() {
        match reader.read(&mut buffer[filled..])? {
            0 => break,
            count => filled += count,
        }
    }
    Ok(filled)
}

pub(crate) fn read_exact_at<R: Read + Seek>(
    reader: &mut R,
    offset: u64,
    len: usize,
) -> Result<Vec<u8>> {
    if len as u64 > MAX_READ_BYTES {
        return Err(Error::Malformed("oversized read"));
    }
    reader.seek(SeekFrom::Start(offset))?;
    let mut buffer = vec![0u8; len];
    reader.read_exact(&mut buffer).map_err(|error| {
        if error.kind() == io::ErrorKind::UnexpectedEof {
            Error::Malformed("truncated file")
        } else {
            Error::Io(error)
        }
    })?;
    Ok(buffer)
}

pub(crate) fn u16_at(bytes: &[u8], offset: usize) -> Result<u16> {
    bytes
        .get(offset..offset + 2)
        .map(|b| u16::from_le_bytes([b[0], b[1]]))
        .ok_or(Error::Malformed("short read"))
}

pub(crate) fn u32_at(bytes: &[u8], offset: usize) -> Result<u32> {
    bytes
        .get(offset..offset + 4)
        .map(|b| u32::from_le_bytes([b[0], b[1], b[2], b[3]]))
        .ok_or(Error::Malformed("short read"))
}

pub(crate) fn u64_at(bytes: &[u8], offset: usize) -> Result<u64> {
    bytes
        .get(offset..offset + 8)
        .map(|b| u64::from_le_bytes(b.try_into().unwrap()))
        .ok_or(Error::Malformed("short read"))
}
