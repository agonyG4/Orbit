//! Icon resources of Windows PE files (`.exe`, `.dll`).
//!
//! The application icon is the first `RT_GROUP_ICON` in resource order (named
//! entries first, then ascending IDs), which is what Windows Explorer shows.
//! The group lists the `RT_ICON` images; the one closest to the requested
//! size wins.

use crate::image::RgbaImage;
use crate::{Error, Result, read_exact_at, u16_at, u32_at};
use std::io::{Read, Seek};

const RT_ICON: u32 = 3;
const RT_GROUP_ICON: u32 = 14;
const RESOURCE_DIRECTORY_INDEX: usize = 2;
const MAX_SECTIONS: usize = 96;
const MAX_RESOURCE_SECTION: u32 = 32 * 1024 * 1024;
const MAX_DIRECTORY_ENTRIES: usize = 4096;

struct Section {
    virtual_address: u32,
    virtual_size: u32,
    raw_offset: u32,
    raw_size: u32,
}

/// The resource section loaded into memory, addressed by RVA.
struct Resources {
    base_rva: u32,
    bytes: Vec<u8>,
    /// Offset of the root resource directory inside `bytes`.
    root: usize,
}

#[derive(Clone, Copy)]
enum EntryName {
    Named,
    Id(u32),
}

struct DirectoryEntry {
    name: EntryName,
    target: u32,
}

impl Resources {
    fn load<R: Read + Seek>(reader: &mut R) -> Result<Self> {
        let dos = read_exact_at(reader, 0, 64)?;
        if &dos[..2] != b"MZ" {
            return Err(Error::Unsupported);
        }
        let pe_offset = u32_at(&dos, 0x3c)? as u64;
        let headers = read_exact_at(reader, pe_offset, 24)?;
        if &headers[..4] != b"PE\0\0" {
            return Err(Error::Unsupported);
        }
        let section_count = u16_at(&headers, 6)? as usize;
        let optional_size = u16_at(&headers, 20)? as usize;
        if section_count == 0 || section_count > MAX_SECTIONS || optional_size < 2 {
            return Err(Error::Malformed("PE header"));
        }
        let optional = read_exact_at(reader, pe_offset + 24, optional_size)?;
        let data_directories = match u16_at(&optional, 0)? {
            0x10b => 96,
            0x20b => 112,
            _ => return Err(Error::Malformed("PE optional header magic")),
        };
        let directory = data_directories + RESOURCE_DIRECTORY_INDEX * 8;
        let resource_rva = u32_at(&optional, directory).map_err(|_| Error::NoIcon)?;
        let resource_size = u32_at(&optional, directory + 4).map_err(|_| Error::NoIcon)?;
        if resource_rva == 0 || resource_size == 0 {
            return Err(Error::NoIcon);
        }

        let table = read_exact_at(
            reader,
            pe_offset + 24 + optional_size as u64,
            section_count * 40,
        )?;
        let sections: Vec<Section> = table
            .chunks_exact(40)
            .map(|s| Section {
                virtual_size: u32::from_le_bytes(s[8..12].try_into().unwrap()),
                virtual_address: u32::from_le_bytes(s[12..16].try_into().unwrap()),
                raw_size: u32::from_le_bytes(s[16..20].try_into().unwrap()),
                raw_offset: u32::from_le_bytes(s[20..24].try_into().unwrap()),
            })
            .collect();
        let section = sections
            .iter()
            .find(|s| {
                let span = s.virtual_size.max(s.raw_size);
                resource_rva >= s.virtual_address
                    && resource_rva < s.virtual_address.saturating_add(span)
            })
            .ok_or(Error::Malformed("resource directory outside sections"))?;
        let length = section.raw_size.min(MAX_RESOURCE_SECTION);
        let bytes = read_exact_at(reader, section.raw_offset as u64, length as usize)?;
        Ok(Self {
            base_rva: section.virtual_address,
            root: (resource_rva - section.virtual_address) as usize,
            bytes,
        })
    }

    fn directory(&self, offset: usize) -> Result<Vec<DirectoryEntry>> {
        let named = u16_at(&self.bytes, offset + 12)? as usize;
        let ids = u16_at(&self.bytes, offset + 14)? as usize;
        let count = named + ids;
        if count > MAX_DIRECTORY_ENTRIES {
            return Err(Error::Malformed("resource directory too large"));
        }
        (0..count)
            .map(|index| {
                let entry = offset + 16 + index * 8;
                let name = u32_at(&self.bytes, entry)?;
                let target = u32_at(&self.bytes, entry + 4)?;
                Ok(DirectoryEntry {
                    name: if name & 0x8000_0000 != 0 {
                        EntryName::Named
                    } else {
                        EntryName::Id(name)
                    },
                    target,
                })
            })
            .collect()
    }

    fn subdirectory(&self, entry: &DirectoryEntry) -> Option<usize> {
        (entry.target & 0x8000_0000 != 0).then(|| self.root + (entry.target & 0x7fff_ffff) as usize)
    }

    /// Follow subdirectories (the language level) to the first data entry.
    fn first_data(&self, entry: &DirectoryEntry, depth: u8) -> Result<&[u8]> {
        if depth > 3 {
            return Err(Error::Malformed("resource tree too deep"));
        }
        match self.subdirectory(entry) {
            Some(offset) => {
                let children = self.directory(offset)?;
                let first = children.first().ok_or(Error::NoIcon)?;
                self.first_data(first, depth + 1)
            }
            None => {
                let data_entry = self.root + entry.target as usize;
                let rva = u32_at(&self.bytes, data_entry)?;
                let size = u32_at(&self.bytes, data_entry + 4)? as usize;
                let start = rva
                    .checked_sub(self.base_rva)
                    .ok_or(Error::Malformed("resource data outside section"))?
                    as usize;
                self.bytes
                    .get(start..start + size)
                    .ok_or(Error::Malformed("resource data outside section"))
            }
        }
    }

    fn type_directory(&self, kind: u32) -> Result<Vec<DirectoryEntry>> {
        let types = self.directory(self.root)?;
        let entry = types
            .iter()
            .find(|e| matches!(e.name, EntryName::Id(id) if id == kind))
            .ok_or(Error::NoIcon)?;
        let offset = self
            .subdirectory(entry)
            .ok_or(Error::Malformed("resource type is not a directory"))?;
        self.directory(offset)
    }
}

struct GroupEntry {
    edge: u32,
    bit_count: u16,
    id: u16,
}

fn parse_group(bytes: &[u8]) -> Result<Vec<GroupEntry>> {
    if u16_at(bytes, 2)? != 1 {
        return Err(Error::Malformed("icon group type"));
    }
    let count = u16_at(bytes, 4)? as usize;
    (0..count)
        .map(|index| {
            let entry = 6 + index * 14;
            let width = *bytes.get(entry).ok_or(Error::Malformed("icon group"))? as u32;
            Ok(GroupEntry {
                edge: if width == 0 { 256 } else { width },
                bit_count: u16_at(bytes, entry + 6)?,
                id: u16_at(bytes, entry + 12)?,
            })
        })
        .collect()
}

/// Smallest image at least `size`, else the largest; deeper colour first.
fn rank(entries: &mut [GroupEntry], size: u32) {
    entries.sort_by_key(|e| {
        let fits = e.edge >= size;
        (
            !fits,
            if fits { e.edge } else { u32::MAX - e.edge },
            u16::MAX - e.bit_count,
        )
    });
}

pub(crate) fn extract_icon<R: Read + Seek>(reader: &mut R, size: u32) -> Result<RgbaImage> {
    let resources = Resources::load(reader)?;
    let groups = resources.type_directory(RT_GROUP_ICON)?;
    let icons = resources.type_directory(RT_ICON)?;
    let group = groups.first().ok_or(Error::NoIcon)?;
    let mut entries = parse_group(resources.first_data(group, 0)?)?;
    rank(&mut entries, size);
    for entry in &entries {
        let Some(icon) = icons
            .iter()
            .find(|e| matches!(e.name, EntryName::Id(id) if id == entry.id as u32))
        else {
            continue;
        };
        if let Ok(image) = resources
            .first_data(icon, 0)
            .and_then(RgbaImage::decode_icon_resource)
        {
            return Ok(image);
        }
    }
    Err(Error::NoIcon)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn ranking_prefers_smallest_fitting_then_largest() {
        let mut entries = vec![
            GroupEntry {
                edge: 16,
                bit_count: 32,
                id: 1,
            },
            GroupEntry {
                edge: 256,
                bit_count: 32,
                id: 2,
            },
            GroupEntry {
                edge: 64,
                bit_count: 8,
                id: 3,
            },
            GroupEntry {
                edge: 64,
                bit_count: 32,
                id: 4,
            },
        ];
        rank(&mut entries, 48);
        assert_eq!(entries[0].id, 4);
        rank(&mut entries, 512);
        assert_eq!(entries[0].id, 2);
    }

    #[test]
    fn non_pe_input_is_unsupported() {
        let mut cursor = std::io::Cursor::new(vec![0u8; 128]);
        assert!(matches!(
            extract_icon(&mut cursor, 64),
            Err(Error::Unsupported)
        ));
    }
}
