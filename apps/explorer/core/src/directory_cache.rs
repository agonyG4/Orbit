//! Bounded listing cache policy. The Qt adapter owns the rows in each slot.
use std::collections::VecDeque;

const MAX_DIRECTORIES: u8 = 8;
const MAX_ROWS: usize = 20_000;
const MAX_LISTING_ROWS: usize = 5_000;

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct ExplorerListingKey {
    pub path: Vec<u16>,
    pub sort_field: Vec<u16>,
    pub show_hidden: bool,
    pub ascending: bool,
    pub folders_first: bool,
    pub previews: bool,
}

struct Entry {
    key: ExplorerListingKey,
    slot: u8,
    rows: usize,
}

#[derive(Default)]
pub struct ExplorerListingCache {
    displayed: Option<ExplorerListingKey>,
    entries: VecDeque<Entry>,
    rows: usize,
}

#[repr(C)]
#[derive(Default)]
pub struct ExplorerListingChange {
    pub slot: u8,
    pub evicted: u8,
}

impl ExplorerListingCache {
    pub fn set_displayed(&mut self, key: Option<&ExplorerListingKey>) {
        self.displayed = key.cloned();
    }

    pub fn is_displayed(&self, key: &ExplorerListingKey) -> bool {
        self.displayed.as_ref() == Some(key)
    }

    fn position(&self, key: &ExplorerListingKey) -> Option<usize> {
        self.entries.iter().position(|entry| entry.key == *key)
    }

    pub fn peek(&self, key: &ExplorerListingKey) -> u8 {
        self.position(key).map_or(0, |i| self.entries[i].slot)
    }

    pub fn touch(&mut self, key: &ExplorerListingKey) {
        if let Some(entry) = self.position(key).and_then(|i| self.entries.remove(i)) {
            self.entries.push_back(entry);
        }
    }

    fn remove(&mut self, i: usize) -> u8 {
        let entry = self.entries.remove(i).expect("live cache position");
        self.rows -= entry.rows;
        entry.slot
    }

    pub fn discard(&mut self, key: &ExplorerListingKey) -> u8 {
        self.position(key).map_or(0, |i| self.remove(i))
    }

    pub fn remember(&mut self, rows: usize) -> ExplorerListingChange {
        let Some(key) = self.displayed.clone() else {
            return ExplorerListingChange::default();
        };
        let mut change = ExplorerListingChange::default();
        let old = self.discard(&key);
        if old != 0 {
            change.evicted |= 1 << (old - 1);
        }
        if rows > MAX_LISTING_ROWS {
            return change;
        }
        while self.entries.len() >= usize::from(MAX_DIRECTORIES) || self.rows + rows > MAX_ROWS {
            change.evicted |= 1 << (self.remove(0) - 1);
        }

        let occupied = self
            .entries
            .iter()
            .fold(0_u8, |mask, entry| mask | (1 << (entry.slot - 1)));
        let slot = occupied.trailing_ones() as u8 + 1;
        self.entries.push_back(Entry { key, slot, rows });
        self.rows += rows;
        change.slot = slot;
        change
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn key(n: u16) -> ExplorerListingKey {
        ExplorerListingKey {
            path: vec![b'/' as u16, n],
            sort_field: "name".encode_utf16().collect(),
            show_hidden: false,
            ascending: true,
            folders_first: true,
            previews: true,
        }
    }

    fn store(cache: &mut ExplorerListingCache, n: u16, rows: usize) -> ExplorerListingChange {
        cache.set_displayed(Some(&key(n)));
        cache.remember(rows)
    }

    #[test]
    fn raw_path_and_all_listing_options_are_part_of_identity() {
        let mut cache = ExplorerListingCache::default();
        let original = key(0xd800);
        let slot = store(&mut cache, 0xd800, 0).slot;
        assert_ne!(slot, 0);
        assert_eq!(cache.peek(&original), slot);
        for other in [
            key(0xd801),
            ExplorerListingKey {
                sort_field: vec![0],
                ..original.clone()
            },
            ExplorerListingKey {
                show_hidden: true,
                ..original.clone()
            },
            ExplorerListingKey {
                ascending: false,
                ..original.clone()
            },
            ExplorerListingKey {
                folders_first: false,
                ..original.clone()
            },
            ExplorerListingKey {
                previews: false,
                ..original.clone()
            },
        ] {
            assert_eq!(cache.peek(&other), 0);
            assert!(!cache.is_displayed(&other));
        }
    }

    #[test]
    fn touch_promotes_but_peek_does_not() {
        let mut cache = ExplorerListingCache::default();
        for n in 1..=8 {
            assert_eq!(store(&mut cache, n, 0).evicted, 0);
        }
        let first = cache.peek(&key(1));
        let second = cache.peek(&key(2));
        cache.touch(&key(1));
        let change = store(&mut cache, 9, 0);
        assert_eq!(change.evicted, 1 << (second - 1));
        assert_eq!(change.slot, second);
        assert_eq!(cache.peek(&key(1)), first);
        assert_eq!(cache.peek(&key(2)), 0);
    }

    #[test]
    fn row_budget_and_oversized_replacement_report_all_removed_slots() {
        let mut cache = ExplorerListingCache::default();
        let empty = store(&mut cache, 1, 0).slot;
        let first = store(&mut cache, 2, 5_000).slot;
        for n in 3..=5 {
            assert_eq!(store(&mut cache, n, 5_000).evicted, 0);
        }
        let next = store(&mut cache, 6, 1);
        assert_eq!(next.evicted, (1 << (empty - 1)) | (1 << (first - 1)));
        let oversized = store(&mut cache, 6, 5_001);
        assert_eq!(oversized.slot, 0);
        assert_eq!(oversized.evicted, 1 << (next.slot - 1));
        assert_ne!(cache.peek(&key(3)), 0);
        assert_eq!(cache.peek(&key(6)), 0);
        let slot = cache.peek(&key(3));
        assert_eq!(cache.discard(&key(3)), slot);
        assert_eq!(cache.discard(&key(3)), 0);
        cache.set_displayed(None);
        assert_eq!(cache.remember(1).slot, 0);
    }
}
