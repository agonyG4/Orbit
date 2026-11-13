//! AppImage (type 2) icons: the filesystem image starts right after the ELF
//! runtime's section header table, and its root holds `.DirIcon`, normally a
//! symlink to the application's PNG or SVG icon.
//!
//! The image is squashfs (read here directly) or, for uruntime AppImages,
//! DwarFS, whose metadata format has only the official C++ implementation;
//! those are read through its `dwarfsextract` tool when installed.

use crate::image::RgbaImage;
use crate::squashfs::{Inode, Squashfs};
use crate::{Error, Result, read_exact_at, u16_at, u32_at, u64_at};
use std::io::{Read, Seek, Write};
use std::path::{Component, Path, PathBuf};
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

const MAX_SYMLINK_HOPS: usize = 8;
const DWARFS_EXTRACT_TIMEOUT: Duration = Duration::from_secs(10);
const MAX_ICON_FILE_BYTES: u64 = 16 * 1024 * 1024;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Payload {
    Squashfs(u64),
    Dwarfs(u64),
}

/// Locate the filesystem image appended to the ELF runtime.
pub(crate) fn payload<R: Read + Seek>(reader: &mut R) -> Result<Payload> {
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
    let magic = read_exact_at(reader, offset, 6).map_err(|_| Error::Unsupported)?;
    if magic.starts_with(b"hsqs") {
        Ok(Payload::Squashfs(offset))
    } else if magic == b"DWARFS" {
        Ok(Payload::Dwarfs(offset))
    } else {
        Err(Error::Unsupported)
    }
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

pub(crate) fn extract_icon<R: Read + Seek>(
    path: &Path,
    reader: &mut R,
    size: u32,
) -> Result<RgbaImage> {
    let offset = match payload(reader)? {
        Payload::Squashfs(offset) => offset,
        Payload::Dwarfs(offset) => return dwarfs_icon(path, offset, size),
    };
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

/// A private scratch directory removed on drop.
struct ScratchDir(PathBuf);

impl ScratchDir {
    fn new() -> Result<Self> {
        use std::os::unix::fs::DirBuilderExt;
        let nanos = std::time::SystemTime::now()
            .duration_since(std::time::UNIX_EPOCH)
            .map(|d| d.as_nanos())
            .unwrap_or(0);
        let path =
            std::env::temp_dir().join(format!("astrea-file-icon-{}-{nanos}", std::process::id()));
        std::fs::DirBuilder::new().mode(0o700).create(&path)?;
        Ok(Self(path))
    }
}

impl Drop for ScratchDir {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

/// Extract one image path (relative to its root) into `scratch`.
fn dwarfs_extract(image: &Path, offset: u64, scratch: &Path, member: &str) -> Result<()> {
    let mut child = Command::new("dwarfsextract")
        .arg("-i")
        .arg(image)
        .arg("-O")
        .arg(offset.to_string())
        .arg("-o")
        .arg(scratch)
        .arg("--pattern")
        .arg(member)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .spawn()
        // Not installed: DwarFS AppImages simply keep the generic icon.
        .map_err(|_| Error::Unsupported)?;
    let started = Instant::now();
    loop {
        if let Some(status) = child.try_wait()? {
            return if status.success() {
                Ok(())
            } else {
                Err(Error::NoIcon)
            };
        }
        if started.elapsed() > DWARFS_EXTRACT_TIMEOUT {
            let _ = child.kill();
            let _ = child.wait();
            return Err(Error::Io(std::io::Error::other("dwarfsextract timed out")));
        }
        std::thread::sleep(Duration::from_millis(10));
    }
}

/// Normalize a symlink target found at `from` (an image-relative path) to an
/// image-relative path, refusing anything that escapes the root.
fn resolve_member(from: &Path, target: &Path) -> Option<PathBuf> {
    let mut parts: Vec<std::ffi::OsString> = Vec::new();
    if !target.is_absolute() {
        if let Some(parent) = from.parent() {
            parts.extend(parent.components().filter_map(|c| match c {
                Component::Normal(part) => Some(part.to_os_string()),
                _ => None,
            }));
        }
    }
    for component in target.components() {
        match component {
            Component::Normal(part) => parts.push(part.to_os_string()),
            Component::ParentDir => {
                parts.pop()?;
            }
            Component::CurDir | Component::RootDir | Component::Prefix(_) => {}
        }
    }
    (!parts.is_empty()).then(|| parts.iter().collect())
}

fn dwarfs_icon(image: &Path, offset: u64, size: u32) -> Result<RgbaImage> {
    let scratch = ScratchDir::new()?;
    let mut member = PathBuf::from(".DirIcon");
    for _ in 0..=MAX_SYMLINK_HOPS {
        let pattern = member.to_str().ok_or(Error::NoIcon)?;
        dwarfs_extract(image, offset, &scratch.0, pattern)?;
        let extracted = scratch.0.join(&member);
        let metadata = std::fs::symlink_metadata(&extracted).map_err(|_| Error::NoIcon)?;
        if metadata.file_type().is_symlink() {
            let target = std::fs::read_link(&extracted)?;
            member = resolve_member(&member, &target).ok_or(Error::NoIcon)?;
            continue;
        }
        if !metadata.is_file() || metadata.len() > MAX_ICON_FILE_BYTES {
            return Err(Error::NoIcon);
        }
        let bytes = std::fs::read(&extracted)?;
        return decode(&bytes, size);
    }
    Err(Error::Malformed("AppImage symlink loop"))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn symlink_members_stay_inside_the_image() {
        assert_eq!(
            resolve_member(Path::new(".DirIcon"), Path::new("eden.png")),
            Some(PathBuf::from("eden.png"))
        );
        assert_eq!(
            resolve_member(
                Path::new("usr/share/app.png"),
                Path::new("../icons/hicolor/app.svg")
            ),
            Some(PathBuf::from("usr/icons/hicolor/app.svg"))
        );
        assert_eq!(
            resolve_member(Path::new(".DirIcon"), Path::new("/usr/share/app.png")),
            Some(PathBuf::from("usr/share/app.png"))
        );
        assert_eq!(
            resolve_member(Path::new(".DirIcon"), Path::new("../../etc/passwd")),
            None
        );
    }
}
