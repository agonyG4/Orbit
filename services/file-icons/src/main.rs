//! Freedesktop thumbnailer front end:
//!
//!     astrea-file-icon [-s SIZE] INPUT OUTPUT
//!
//! INPUT may be a path or a `file://` URI. OUTPUT receives a PNG.
//! Exit status: 0 written, 1 no icon (definitive), 2 usage, 3 retryable.

use std::path::PathBuf;
use std::process::ExitCode;

fn usage() -> ExitCode {
    eprintln!("usage: astrea-file-icon [-s SIZE] INPUT OUTPUT");
    ExitCode::from(2)
}

fn input_path(value: &str) -> Option<PathBuf> {
    let Some(rest) = value.strip_prefix("file://") else {
        return Some(PathBuf::from(value));
    };
    // Drop an optional host ("file://localhost/...").
    let path = &rest[rest.find('/')?..];
    let bytes = path.as_bytes();
    let mut decoded = Vec::with_capacity(bytes.len());
    let mut index = 0;
    while index < bytes.len() {
        if bytes[index] == b'%' && index + 2 < bytes.len() {
            let hex = std::str::from_utf8(&bytes[index + 1..index + 3]).ok()?;
            decoded.push(u8::from_str_radix(hex, 16).ok()?);
            index += 3;
        } else {
            decoded.push(bytes[index]);
            index += 1;
        }
    }
    use std::os::unix::ffi::OsStringExt;
    Some(PathBuf::from(std::ffi::OsString::from_vec(decoded)))
}

fn main() -> ExitCode {
    let mut args = std::env::args().skip(1);
    let mut size = 256u32;
    let mut positional = Vec::new();
    while let Some(arg) = args.next() {
        match arg.as_str() {
            "-s" | "--size" => match args.next().and_then(|v| v.parse().ok()) {
                Some(value) => size = value,
                None => return usage(),
            },
            _ => positional.push(arg),
        }
    }
    let [input, output] = positional.as_slice() else {
        return usage();
    };
    let Some(input) = input_path(input) else {
        return usage();
    };
    match astrea_file_icons::write_icon_png(&input, size, &PathBuf::from(output)) {
        Ok(()) => ExitCode::SUCCESS,
        Err(error) => {
            eprintln!("astrea-file-icon: {}: {error}", input.display());
            // 1 is definitive (no icon, or a broken file) and may be cached;
            // 3 may change later (missing helper tool, I/O error).
            match error {
                astrea_file_icons::Error::NoIcon | astrea_file_icons::Error::Malformed(_) => {
                    ExitCode::FAILURE
                }
                _ => ExitCode::from(3),
            }
        }
    }
}
