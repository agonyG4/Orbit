//! File chooser wildcard matching with the existing Unix Qt pattern semantics.
use crate::{backend_protocol::array, directory_index_ffi::ExplorerDirectoryKey};
use std::{ffi::c_void, ptr};

// Match QRegularExpression's PCRE2 UTF-16 and case-insensitive options.
const PCRE2_CASELESS: u32 = 0x0000_0008;
const PCRE2_UTF: u32 = 0x0008_0000;

#[link(name = "pcre2-16")]
unsafe extern "C" {
    fn pcre2_compile_16(
        pattern: *const u16,
        length: usize,
        options: u32,
        error: *mut i32,
        offset: *mut usize,
        context: *mut c_void,
    ) -> *mut c_void;
    fn pcre2_code_free_16(code: *mut c_void);
    fn pcre2_match_data_create_from_pattern_16(
        code: *const c_void,
        context: *mut c_void,
    ) -> *mut c_void;
    fn pcre2_match_data_free_16(data: *mut c_void);
    fn pcre2_match_16(
        code: *const c_void,
        subject: *const u16,
        length: usize,
        start: usize,
        options: u32,
        data: *mut c_void,
        context: *mut c_void,
    ) -> i32;
}

fn wildcard(pattern: &[u16]) -> Option<Vec<u16>> {
    let mut result: Vec<_> = r"\A(?:(?s:".encode_utf16().collect();
    let mut units = pattern.iter().copied().peekable();
    while let Some(unit) = units.next() {
        match u8::try_from(unit).ok() {
            Some(b'*') => result.extend("[^/]*".encode_utf16()),
            Some(b'?') => result.extend("[^/]".encode_utf16()),
            Some(b'[') => {
                result.push(unit);
                if units.next_if_eq(&u16::from(b'!')).is_some() {
                    result.push(u16::from(b'^'));
                }
                if let Some(first) = units.next_if_eq(&u16::from(b']')) {
                    result.push(first);
                }
                for member in units.by_ref() {
                    if member == u16::from(b'/') {
                        return None;
                    }
                    if member == u16::from(b'\\') {
                        result.push(member);
                    }
                    result.push(member);
                    if member == u16::from(b']') {
                        break;
                    }
                }
            }
            Some(b'$' | b'(' | b')' | b'+' | b'.' | b'^' | b'{' | b'}' | b'|' | b'\\') => {
                result.extend([u16::from(b'\\'), unit]);
            }
            _ => result.push(unit),
        }
    }
    result.extend(r"))\z".encode_utf16());
    Some(result)
}

fn matches(name: &[u16], pattern: &[u16]) -> bool {
    let Some(pattern) = wildcard(pattern) else {
        return false;
    };
    let mut error = 0;
    let mut offset = 0;
    // PCRE2 borrows the buffers for each call and owns the allocated handles.
    unsafe {
        let code = pcre2_compile_16(
            pattern.as_ptr(),
            pattern.len(),
            PCRE2_CASELESS | PCRE2_UTF,
            &mut error,
            &mut offset,
            ptr::null_mut(),
        );
        if code.is_null() {
            return false;
        }
        let data = pcre2_match_data_create_from_pattern_16(code, ptr::null_mut());
        let matched = !data.is_null()
            && pcre2_match_16(code, name.as_ptr(), name.len(), 0, 0, data, ptr::null_mut()) >= 0;
        if !data.is_null() {
            pcre2_match_data_free_16(data);
        }
        pcre2_code_free_16(code);
        matched
    }
}

pub(crate) fn matches_patterns(is_directory: bool, name: &[u16], patterns: &[Vec<u16>]) -> bool {
    is_directory || patterns.is_empty() || patterns.iter().any(|pattern| matches(name, pattern))
}

/// # Safety
/// All descriptors and their UTF-16 ranges must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_facade_dialog_matches(
    is_directory: bool,
    name: ExplorerDirectoryKey,
    patterns: *const ExplorerDirectoryKey,
    count: usize,
) -> bool {
    if is_directory || count == 0 {
        return true;
    }
    let (Ok(name), Some(patterns)) = (unsafe { name.units() }, unsafe { array(patterns, count) })
    else {
        return false;
    };
    patterns
        .iter()
        .any(|pattern| unsafe { pattern.units() }.is_ok_and(|pattern| matches(name, pattern)))
}
