//! Read-only squashfs 4.0 access, enough to look up a path and read a small
//! regular file or symlink. Supports gzip, xz and zstd compression.

use crate::{Error, Result, read_exact_at, u16_at, u32_at, u64_at};
use std::io::{Read, Seek};

const MAGIC: u32 = 0x7371_7368; // "hsqs"
const METADATA_BLOCK: usize = 8192;
const MAX_FILE_BYTES: u64 = 16 * 1024 * 1024;
const NO_FRAGMENT: u32 = 0xffff_ffff;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Compression {
    Gzip,
    Xz,
    Zstd,
}

pub(crate) struct Squashfs<'r, R> {
    reader: &'r mut R,
    /// Absolute file offset of the superblock.
    base: u64,
    compression: Compression,
    block_size: u32,
    root_inode: u64,
    inode_table: u64,
    directory_table: u64,
    fragment_table: u64,
}

#[derive(Debug)]
pub(crate) enum Inode {
    Directory {
        block_index: u32,
        block_offset: u16,
        size: u32,
    },
    File {
        blocks_start: u64,
        size: u64,
        fragment: u32,
        fragment_offset: u32,
        block_sizes: Vec<u32>,
    },
    Symlink(Vec<u8>),
    Other,
}

impl<'r, R: Read + Seek> Squashfs<'r, R> {
    pub(crate) fn open(reader: &'r mut R, base: u64) -> Result<Self> {
        let superblock = read_exact_at(reader, base, 96)?;
        if u32_at(&superblock, 0)? != MAGIC {
            return Err(Error::Malformed("squashfs magic"));
        }
        if u16_at(&superblock, 28)? != 4 {
            return Err(Error::Malformed("squashfs version"));
        }
        let compression = match u16_at(&superblock, 20)? {
            1 => Compression::Gzip,
            4 => Compression::Xz,
            6 => Compression::Zstd,
            _ => return Err(Error::Malformed("unsupported squashfs compression")),
        };
        let block_size = u32_at(&superblock, 12)?;
        if !(4096..=1024 * 1024).contains(&block_size) {
            return Err(Error::Malformed("squashfs block size"));
        }
        Ok(Self {
            reader,
            base,
            compression,
            block_size,
            root_inode: u64_at(&superblock, 32)?,
            inode_table: u64_at(&superblock, 64)?,
            directory_table: u64_at(&superblock, 72)?,
            fragment_table: u64_at(&superblock, 80)?,
        })
    }

    fn decompress(&self, data: &[u8], limit: usize) -> Result<Vec<u8>> {
        let mut output = Vec::new();
        let result = match self.compression {
            Compression::Gzip => flate2::read::ZlibDecoder::new(data)
                .take(limit as u64 + 1)
                .read_to_end(&mut output)
                .map(|_| ()),
            Compression::Xz => {
                lzma_rs::xz_decompress(&mut std::io::BufReader::new(data), &mut output)
                    .map_err(|_| std::io::Error::other("xz"))
            }
            Compression::Zstd => ruzstd::decoding::StreamingDecoder::new(data)
                .map_err(|_| std::io::Error::other("zstd"))
                .and_then(|decoder| decoder.take(limit as u64 + 1).read_to_end(&mut output))
                .map(|_| ()),
        };
        result.map_err(|_| Error::Malformed("squashfs decompression"))?;
        if output.len() > limit {
            return Err(Error::Malformed("squashfs block too large"));
        }
        Ok(output)
    }

    /// Read one metadata block at `position` (relative to the superblock);
    /// returns its contents and the position of the next block.
    fn metadata_block(&mut self, position: u64) -> Result<(Vec<u8>, u64)> {
        let header = read_exact_at(self.reader, self.base + position, 2)?;
        let header = u16_at(&header, 0)?;
        let length = (header & 0x7fff) as usize;
        if length == 0 || length > METADATA_BLOCK {
            return Err(Error::Malformed("squashfs metadata block"));
        }
        let raw = read_exact_at(self.reader, self.base + position + 2, length)?;
        let block = if header & 0x8000 != 0 {
            raw
        } else {
            self.decompress(&raw, METADATA_BLOCK)?
        };
        Ok((block, position + 2 + length as u64))
    }

    /// Read `length` bytes of a metadata stream starting at block `block`
    /// (relative to `table`) and `offset` inside its uncompressed contents.
    fn metadata(
        &mut self,
        table: u64,
        block: u64,
        offset: usize,
        length: usize,
    ) -> Result<Vec<u8>> {
        if length as u64 > MAX_FILE_BYTES {
            return Err(Error::Malformed("squashfs metadata too large"));
        }
        let mut position = table + block;
        let mut skip = offset;
        let mut output = Vec::with_capacity(length);
        while output.len() < length {
            let (contents, next) = self.metadata_block(position)?;
            let available = contents
                .get(skip..)
                .ok_or(Error::Malformed("squashfs offset"))?;
            let wanted = (length - output.len()).min(available.len());
            output.extend_from_slice(&available[..wanted]);
            skip = 0;
            position = next;
        }
        Ok(output)
    }

    pub(crate) fn inode(&mut self, reference: u64) -> Result<Inode> {
        let block = reference >> 16;
        let offset = (reference & 0xffff) as usize;
        // Largest fixed header we parse is 56 bytes (extended file).
        let head = self
            .metadata(self.inode_table, block, offset, 64)
            .or_else(|_| {
                // The inode may sit at the very end of the table; read less.
                self.metadata(self.inode_table, block, offset, 32)
            })?;
        let kind = u16_at(&head, 0)?;
        Ok(match kind {
            1 => Inode::Directory {
                block_index: u32_at(&head, 16)?,
                size: u16_at(&head, 24)? as u32,
                block_offset: u16_at(&head, 26)?,
            },
            8 => Inode::Directory {
                size: u32_at(&head, 20)?,
                block_index: u32_at(&head, 24)?,
                block_offset: u16_at(&head, 34)?,
            },
            2 | 9 => {
                let (blocks_start, size, fragment, fragment_offset, header_len) = if kind == 2 {
                    (
                        u32_at(&head, 16)? as u64,
                        u32_at(&head, 28)? as u64,
                        u32_at(&head, 20)?,
                        u32_at(&head, 24)?,
                        32,
                    )
                } else {
                    (
                        u64_at(&head, 16)?,
                        u64_at(&head, 24)?,
                        u32_at(&head, 44)?,
                        u32_at(&head, 48)?,
                        56,
                    )
                };
                if size > MAX_FILE_BYTES {
                    return Err(Error::Malformed("squashfs file too large"));
                }
                let full_blocks = size / self.block_size as u64;
                let count = if fragment == NO_FRAGMENT && size % self.block_size as u64 != 0 {
                    full_blocks + 1
                } else {
                    full_blocks
                } as usize;
                let sizes =
                    self.metadata(self.inode_table, block, offset + header_len, count * 4)?;
                Inode::File {
                    blocks_start,
                    size,
                    fragment,
                    fragment_offset,
                    block_sizes: sizes
                        .chunks_exact(4)
                        .map(|b| u32::from_le_bytes(b.try_into().unwrap()))
                        .collect(),
                }
            }
            3 | 10 => {
                let target_len = u32_at(&head, 20)? as usize;
                if target_len > 4096 {
                    return Err(Error::Malformed("squashfs symlink too long"));
                }
                Inode::Symlink(self.metadata(self.inode_table, block, offset + 24, target_len)?)
            }
            _ => Inode::Other,
        })
    }

    /// Look up `name` in a directory inode; returns the child inode reference.
    pub(crate) fn lookup(&mut self, directory: &Inode, name: &[u8]) -> Result<Option<u64>> {
        Ok(self
            .entries(directory)?
            .into_iter()
            .find(|(entry, _)| entry == name)
            .map(|(_, reference)| reference))
    }

    pub(crate) fn entries(&mut self, directory: &Inode) -> Result<Vec<(Vec<u8>, u64)>> {
        let Inode::Directory {
            block_index,
            block_offset,
            size,
        } = *directory
        else {
            return Err(Error::Malformed("not a squashfs directory"));
        };
        // The stored size counts three bytes for "." and "..".
        let length = size.saturating_sub(3) as usize;
        let listing = self.metadata(
            self.directory_table,
            block_index as u64,
            block_offset as usize,
            length,
        )?;
        let mut entries = Vec::new();
        let mut cursor = 0;
        while cursor + 12 <= listing.len() {
            let count = u32_at(&listing, cursor)? as usize + 1;
            let start = u32_at(&listing, cursor + 4)? as u64;
            cursor += 12;
            if count > 256 {
                return Err(Error::Malformed("squashfs directory header"));
            }
            for _ in 0..count {
                let offset = u16_at(&listing, cursor)? as u64;
                let name_len = u16_at(&listing, cursor + 6)? as usize + 1;
                let name = listing
                    .get(cursor + 8..cursor + 8 + name_len)
                    .ok_or(Error::Malformed("squashfs directory entry"))?;
                entries.push((name.to_vec(), (start << 16) | offset));
                cursor += 8 + name_len;
            }
        }
        Ok(entries)
    }

    pub(crate) fn root(&mut self) -> Result<Inode> {
        self.inode(self.root_inode)
    }

    pub(crate) fn read_file(&mut self, file: &Inode) -> Result<Vec<u8>> {
        let Inode::File {
            blocks_start,
            size,
            fragment,
            fragment_offset,
            ref block_sizes,
        } = *file
        else {
            return Err(Error::Malformed("not a squashfs file"));
        };
        let block_size = self.block_size as usize;
        let mut output = Vec::with_capacity(size as usize);
        let mut position = blocks_start;
        for &word in block_sizes {
            let stored = (word & 0x00ff_ffff) as usize;
            let remaining = size as usize - output.len();
            let expected = remaining.min(block_size);
            if stored == 0 {
                output.resize(output.len() + expected, 0);
                continue;
            }
            let raw = read_exact_at(self.reader, self.base + position, stored)?;
            position += stored as u64;
            let block = if word & (1 << 24) != 0 {
                raw
            } else {
                self.decompress(&raw, block_size)?
            };
            output.extend_from_slice(&block[..expected.min(block.len())]);
        }
        if fragment != NO_FRAGMENT && (output.len() as u64) < size {
            let tail = size as usize - output.len();
            let block = self.fragment_block(fragment)?;
            let start = fragment_offset as usize;
            output.extend_from_slice(
                block
                    .get(start..start + tail)
                    .ok_or(Error::Malformed("squashfs fragment"))?,
            );
        }
        if output.len() as u64 != size {
            return Err(Error::Malformed("squashfs file size"));
        }
        Ok(output)
    }

    fn fragment_block(&mut self, index: u32) -> Result<Vec<u8>> {
        // The table is an array of pointers to metadata blocks of 512 entries.
        let pointer_position = self.fragment_table + (index as u64 / 512) * 8;
        let pointer = read_exact_at(self.reader, self.base + pointer_position, 8)?;
        let block = u64_at(&pointer, 0)?;
        let entry = self.metadata(0, block, (index as usize % 512) * 16, 16)?;
        let start = u64_at(&entry, 0)?;
        let word = u32_at(&entry, 8)?;
        let stored = (word & 0x00ff_ffff) as usize;
        let raw = read_exact_at(self.reader, self.base + start, stored)?;
        if word & (1 << 24) != 0 {
            Ok(raw)
        } else {
            self.decompress(&raw, self.block_size as usize)
        }
    }
}
