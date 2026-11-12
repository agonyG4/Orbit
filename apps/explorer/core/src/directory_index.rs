//! Exact Qt path identity and generation-aware row planning, without Qt data.
use std::collections::{HashMap, HashSet};
use std::rc::Rc;
#[derive(Default)]
struct Locations {
    slots: Vec<usize>,
    first: usize,
}
pub struct DirectoryIndex {
    generation: u64,
    epoch: u64,
    keys: Vec<Rc<[u16]>>,
    positions: HashMap<Rc<[u16]>, Locations>,
    live: Vec<bool>,
    tree: Vec<usize>,
    count: usize,
    structural_change: bool,
}
impl Default for DirectoryIndex {
    fn default() -> Self {
        Self::from_shared(Vec::new(), 0, 0)
    }
}
pub struct Replacement {
    expected_epoch: u64,
    candidate: Option<DirectoryIndex>,
}
pub struct RowsPlan {
    pub epoch: u64,
    pub rows: Vec<isize>,
    pub removal: bool,
    cursor: usize,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct MetadataFieldPatch {
    pub field: i32,
    pub role: i32,
}

#[repr(C)]
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct EntryField {
    pub field: i32,
}

const ENTRY_FIELDS: [(&str, i32); 32] = [
    ("fileName", 1),
    ("filePath", 2),
    ("fileUrl", 3),
    ("fileIsDir", 4),
    ("fileExecutable", 5),
    ("fileHidden", 6),
    ("fileSize", 7),
    ("fileModified", 8),
    ("fileKind", 9),
    ("filePreviewUrl", 10),
    ("filePreviewTier", 11),
    ("fileRemote", 12),
    ("fileMetadataLimited", 13),
    ("fileFilesystem", 14),
    ("lastAccessed", 15),
    ("recentSource", 16),
    ("fileIconName", 17),
    ("fileIconNames", 18),
    ("fileIconFileUrl", 19),
    ("fileIconFileVersion", 20),
    ("fileEmblemNames", 21),
    ("fileIconMetadataReady", 22),
    ("fileIsSymlink", 23),
    ("fileSymlinkBroken", 24),
    ("trashItemId", 25),
    ("trashInfoPath", 26),
    ("trashLocationId", 27),
    ("trashOriginalPath", 28),
    ("trashDeletionDate", 29),
    ("trashMountTopdir", 30),
    ("trashAvailable", 31),
    ("trashOrphanState", 32),
];

/// Selects present entry fields in the canonical DirectoryEntry order and
/// applies the path-presence policy without interpreting UTF-16 code units.
pub fn entry_field_plan<P: AsRef<[u16]>>(keys: &[&str], file_path: P) -> (bool, Vec<EntryField>) {
    let present: HashSet<&str> = keys.iter().copied().collect();
    let include = !file_path.as_ref().is_empty();
    let fields = ENTRY_FIELDS
        .iter()
        .filter_map(|(key, field)| {
            present
                .contains(key)
                .then_some(EntryField { field: *field })
        })
        .collect();
    (include, fields)
}

const METADATA_FIELDS: [(&str, i32, i32); 22] = [
    ("fileName", 1, 257),
    ("fileUrl", 2, 259),
    ("fileIsDir", 3, 260),
    ("fileExecutable", 4, 261),
    ("fileHidden", 5, 262),
    ("fileSize", 6, 263),
    ("fileModified", 7, 264),
    ("fileKind", 8, 265),
    ("filePreviewUrl", 9, 266),
    ("fileRemote", 10, 267),
    ("fileMetadataLimited", 11, 268),
    ("fileFilesystem", 12, 269),
    ("lastAccessed", 13, 270),
    ("recentSource", 14, 271),
    ("fileIconName", 15, 272),
    ("fileIconNames", 16, 273),
    ("fileIconFileUrl", 17, 274),
    ("fileIconFileVersion", 18, 275),
    ("fileEmblemNames", 19, 276),
    ("fileIconMetadataReady", 20, 277),
    ("fileIsSymlink", 21, 278),
    ("fileSymlinkBroken", 22, 279),
];

pub fn metadata_patch_plan(keys: &[&str]) -> Vec<MetadataFieldPatch> {
    let present: HashSet<&str> = keys.iter().copied().collect();
    METADATA_FIELDS
        .iter()
        .filter_map(|(key, field, role)| {
            present.contains(key).then_some(MetadataFieldPatch {
                field: *field,
                role: *role,
            })
        })
        .collect()
}

impl DirectoryIndex {
    fn from_shared(keys: Vec<Rc<[u16]>>, generation: u64, epoch: u64) -> Self {
        let mut positions: HashMap<Rc<[u16]>, Locations> = HashMap::with_capacity(keys.len());
        for (slot, key) in keys.iter().enumerate() {
            positions.entry(key.clone()).or_default().slots.push(slot);
        }
        let count = keys.len();
        // Fenwick ranks/selects maintain live row positions during Qt's individual
        // remove-row notifications. Ordinary dense lookups need only the hash map.
        let tree = (0..=count)
            .map(|i| if i == 0 { 0 } else { i & i.wrapping_neg() })
            .collect();
        Self {
            generation,
            epoch,
            keys,
            positions,
            live: vec![true; count],
            tree,
            count,
            structural_change: false,
        }
    }
    pub fn accepts_replace(&self, generation: u64) -> bool {
        !self.structural_change && generation >= self.generation
    }
    pub fn accepts_update(&self, generation: u64) -> bool {
        !self.structural_change && generation == self.generation
    }
    pub fn begin_structural_change(&mut self) -> bool {
        if self.structural_change {
            return false;
        }
        self.structural_change = true;
        true
    }
    pub fn end_structural_change(&mut self) {
        self.structural_change = false;
    }
    pub fn is_structural_change(&self) -> bool {
        self.structural_change
    }
    pub fn generation(&self) -> u64 {
        self.generation
    }
    pub fn epoch(&self) -> u64 {
        self.epoch
    }
    pub fn len(&self) -> usize {
        self.count
    }
    pub fn find(&self, key: &[u16]) -> Option<usize> {
        let locations = self.positions.get(key)?;
        let slot = *locations.slots.get(locations.first)?;
        if self.count == self.keys.len() {
            return Some(slot);
        }
        let mut i = slot + 1;
        let mut rank = 0;
        while i > 0 {
            rank += self.tree[i];
            i -= i & i.wrapping_neg();
        }
        Some(rank - 1)
    }
    pub fn prepare_replace(&self, paths: Vec<Vec<u16>>, generation: u64) -> Option<Replacement> {
        if !self.accepts_replace(generation) {
            return None;
        }
        Some(Replacement {
            expected_epoch: self.epoch,
            candidate: Some(Self::from_shared(
                paths.into_iter().map(Rc::from).collect(),
                generation,
                0,
            )),
        })
    }
    pub fn commit_replace(&mut self, plan: &mut Replacement) -> bool {
        if plan.expected_epoch != self.epoch {
            return false;
        }
        let Some(mut next) = plan.candidate.take() else {
            return false;
        };
        next.epoch = self.epoch.wrapping_add(1);
        next.structural_change = self.structural_change;
        *self = next;
        true
    }
    pub fn metadata_plan<P: AsRef<[u16]>>(&self, paths: &[P], generation: u64) -> Option<RowsPlan> {
        if !self.accepts_update(generation) {
            return None;
        }
        Some(RowsPlan {
            epoch: self.epoch,
            rows: paths
                .iter()
                .map(|p| {
                    let p = p.as_ref();
                    if p.is_empty() {
                        -1
                    } else {
                        self.find(p).map_or(-1, |row| row as isize)
                    }
                })
                .collect(),
            removal: false,
            cursor: 0,
        })
    }
    pub fn removal_plan<P: AsRef<[u16]>>(&self, paths: &[P], generation: u64) -> Option<RowsPlan> {
        if !self.accepts_update(generation) {
            return None;
        }
        let requested: HashSet<&[u16]> = paths.iter().map(AsRef::as_ref).collect();
        let mut rows = Vec::new();
        for key in requested {
            if let Some(locations) = self.positions.get(key) {
                for &slot in &locations.slots[locations.first..] {
                    if !self.live[slot] {
                        continue;
                    }
                    let mut i = slot + 1;
                    let mut rank = 0;
                    while i > 0 {
                        rank += self.tree[i];
                        i -= i & i.wrapping_neg();
                    }
                    rows.push((rank - 1) as isize);
                }
            }
        }
        rows.sort_unstable_by(|a, b| b.cmp(a));
        Some(RowsPlan {
            epoch: self.epoch,
            rows,
            removal: true,
            cursor: 0,
        })
    }
    fn slot_for_row(&self, row: usize) -> Option<usize> {
        if row >= self.count {
            return None;
        }
        let mut remaining = row + 1;
        let mut slot = 0;
        let mut step = 1usize << (usize::BITS - 1 - self.keys.len().leading_zeros());
        while step > 0 {
            let next = slot + step;
            if next < self.tree.len() && self.tree[next] < remaining {
                remaining -= self.tree[next];
                slot = next;
            }
            step >>= 1;
        }
        Some(slot)
    }
    pub fn remove_step(&mut self, plan: &mut RowsPlan) -> bool {
        if !plan.removal || self.epoch != plan.epoch.wrapping_add(plan.cursor as u64) {
            return false;
        }
        let Some(&row) = plan.rows.get(plan.cursor) else {
            return false;
        };
        let Ok(row) = usize::try_from(row) else {
            return false;
        };
        let Some(slot) = self.slot_for_row(row) else {
            return false;
        };
        self.live[slot] = false;
        self.count -= 1;
        let mut i = slot + 1;
        while i < self.tree.len() {
            self.tree[i] -= 1;
            i += i & i.wrapping_neg();
        }
        let key = &self.keys[slot];
        let empty = if let Some(locations) = self.positions.get_mut(key.as_ref()) {
            while locations.first < locations.slots.len()
                && !self.live[locations.slots[locations.first]]
            {
                locations.first += 1;
            }
            locations.first == locations.slots.len()
        } else {
            false
        };
        if empty {
            self.positions.remove(key.as_ref());
        }
        self.epoch = self.epoch.wrapping_add(1);
        plan.cursor += 1;
        if plan.cursor == plan.rows.len() {
            // Rebuild once per batch, never once per removed row. Release tombstone
            // keys and restore the dense O(1)-expected lookup path.
            let keys = self
                .keys
                .iter()
                .zip(&self.live)
                .filter(|(_, live)| **live)
                .map(|(key, _)| key.clone())
                .collect();
            *self = Self::from_shared(keys, self.generation, self.epoch);
        }
        true
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn metadata_patch_plan_uses_only_present_supported_fields_in_stable_order() {
        let plan = metadata_patch_plan(&[
            "fileRemote",
            "fileSize",
            "filePath",
            "filePreviewTier",
            "trashItemId",
            "fileKind",
            "fileRemote",
        ]);

        assert_eq!(
            plan.iter()
                .map(|patch| (patch.field, patch.role))
                .collect::<Vec<_>>(),
            vec![(6, 263), (8, 265), (10, 267)]
        );
    }

    #[test]
    fn metadata_patch_plan_is_empty_for_absent_or_unsupported_fields() {
        assert!(metadata_patch_plan(&[]).is_empty());
        assert!(metadata_patch_plan(&["filePath", "filePreviewTier", "trashItemId"]).is_empty());
    }

    #[test]
    fn entry_field_plan_preserves_presence_order_and_exact_utf16_path_policy() {
        let path = [b'/' as u16, 0xD800];
        let (include, fields) = entry_field_plan(
            &[
                "trashOrphanState",
                "fileUrl",
                "fileName",
                "fileUrl",
                "unknown",
            ],
            path,
        );
        assert!(include);
        assert_eq!(
            fields.iter().map(|field| field.field).collect::<Vec<_>>(),
            [1, 3, 32]
        );
        assert!(!entry_field_plan::<&[u16]>(&["filePath"], &[]).0);
    }

    #[test]
    fn entry_field_plan_does_not_treat_an_absent_key_as_present() {
        let (include, fields) = entry_field_plan(&["filePath"], [b'/' as u16, b't' as u16]);
        assert!(include);
        assert_eq!(fields, [EntryField { field: 2 }]);
    }

    fn key(s: &str) -> Vec<u16> {
        s.encode_utf16().collect()
    }
    fn paths(values: &[&str]) -> Vec<Vec<u16>> {
        values.iter().map(|s| key(s)).collect()
    }
    fn replace(index: &mut DirectoryIndex, values: &[&str], generation: u64) {
        let mut plan = index.prepare_replace(paths(values), generation).unwrap();
        assert!(index.commit_replace(&mut plan));
    }
    #[test]
    #[ignore = "manual core-only benchmark: run with --release --ignored --nocapture --test-threads=1"]
    #[expect(
        clippy::assertions_on_constants,
        reason = "The ignored manual benchmark must reject debug execution at runtime, not prevent ordinary test compilation"
    )]
    fn lookup_benchmark() {
        use std::{hint::black_box, time::Instant};
        assert!(!cfg!(debug_assertions), "benchmark requires --release");
        println!(
            "core_only_utf16_lookup,queries=256,rounds=5,hits=80%,excludes_Qt_FFI_and_rendering"
        );
        println!("rows,build_ms,index_ns_per_query,linear_ns_per_query,speedup");
        for count in [1_000usize, 10_000, 100_000] {
            let paths: Vec<_> = (0..count)
                .map(|i| key(&format!("/fixture/写真-{i:06}.png")))
                .collect();
            let queries: Vec<_> = (0..256)
                .map(|i| {
                    if i % 5 == 0 {
                        key(&format!("/missing/写真-{i:06}.png"))
                    } else {
                        paths[(i * 7919) % count].clone()
                    }
                })
                .collect();
            let mut index = DirectoryIndex::default();
            let build = Instant::now();
            let mut plan = index.prepare_replace(paths.clone(), 1).unwrap();
            assert!(index.commit_replace(&mut plan));
            let build_ms = build.elapsed().as_secs_f64() * 1000.;
            let indexed = || -> usize {
                queries
                    .iter()
                    .map(|q| black_box(index.find(black_box(q.as_slice()))).map_or(0, |i| i + 1))
                    .sum()
            };
            let linear = || -> usize {
                queries
                    .iter()
                    .map(|q| {
                        let q = black_box(q.as_slice());
                        black_box(paths.iter().position(|p| p.as_slice() == q)).map_or(0, |i| i + 1)
                    })
                    .sum()
            };
            assert_eq!(black_box(indexed()), black_box(linear()));
            let mut indexed_times = Vec::new();
            let mut linear_times = Vec::new();
            for round in 0..5 {
                let mut measure_indexed = || {
                    let start = Instant::now();
                    let result = black_box(indexed());
                    indexed_times.push(start.elapsed().as_nanos());
                    result
                };
                let mut measure_linear = || {
                    let start = Instant::now();
                    let result = black_box(linear());
                    linear_times.push(start.elapsed().as_nanos());
                    result
                };
                let (a, b) = if round % 2 == 0 {
                    (measure_indexed(), measure_linear())
                } else {
                    let b = measure_linear();
                    (measure_indexed(), b)
                };
                assert_eq!(a, b);
            }
            indexed_times.sort_unstable();
            linear_times.sort_unstable();
            let indexed = indexed_times[2] as f64 / queries.len() as f64;
            let linear = linear_times[2] as f64 / queries.len() as f64;
            println!(
                "{count},{build_ms:.3},{indexed:.1},{linear:.1},{:.1}",
                linear / indexed
            );
        }
    }
    #[test]
    fn exact_utf16_identity_preserves_duplicates_empty_keys_and_unpaired_surrogates() {
        let mut index = DirectoryIndex::default();
        let mut plan = index
            .prepare_replace(
                vec![
                    key("/a"),
                    key("/a"),
                    key(""),
                    vec![0xd800],
                    vec![0xdc00],
                    key("/a/."),
                ],
                1,
            )
            .unwrap();
        assert!(index.commit_replace(&mut plan));
        assert_eq!(index.find(&key("/a")), Some(0));
        assert_eq!(index.find(&[]), Some(2));
        assert_eq!(index.find(&[0xd800]), Some(3));
        assert_eq!(index.find(&[0xdc00]), Some(4));
        assert_eq!(index.find(&key("/A")), None);
        assert_eq!(index.find(&key("/a/.")), Some(5));
    }
    #[test]
    fn replacement_generation_rules_and_equal_generation_epochs_reject_stale_work() {
        let mut index = DirectoryIndex::default();
        replace(&mut index, &["a", "b"], 7);
        assert!(index.prepare_replace(paths(&["old"]), 6).is_none());
        let updates = index
            .metadata_plan(&paths(&["b", "", "missing", "a"]), 7)
            .unwrap();
        assert_eq!(updates.rows, [1, -1, -1, 0]);
        assert!(index.metadata_plan(&paths(&["a"]), 6).is_none());
        let mut stale = index.prepare_replace(paths(&["stale"]), 7).unwrap();
        replace(&mut index, &["b", "a"], 7);
        assert_ne!(updates.epoch, index.epoch());
        assert!(!index.commit_replace(&mut stale));
        assert_eq!(index.find(&key("a")), Some(1));
    }
    #[test]
    fn structural_change_blocks_mutations_and_survives_replacement_commit() {
        let mut index = DirectoryIndex::default();
        assert!(index.begin_structural_change());
        assert!(index.is_structural_change());
        assert!(!index.begin_structural_change());
        assert!(!index.accepts_replace(1));
        assert!(!index.accepts_update(0));

        // The Qt adapter commits the native replacement between beginResetModel
        // and endResetModel, while this guard must stay active through both signals.
        let plan = index.prepare_replace(paths(&["row"]), 1);
        assert!(plan.is_none());
        index.end_structural_change();
        assert!(!index.is_structural_change());
        assert!(index.accepts_replace(1));
        let mut plan = index.prepare_replace(paths(&["row"]), 1).unwrap();
        assert!(index.begin_structural_change());
        assert!(index.commit_replace(&mut plan));
        assert!(index.is_structural_change());
        assert!(!index.accepts_update(1));
        index.end_structural_change();
        assert!(index.accepts_update(1));
    }
    #[test]
    fn descending_removal_preserves_live_row_queries_between_notifications() {
        let mut index = DirectoryIndex::default();
        replace(&mut index, &["a", "b", "a", "c", "", "d"], 2);
        let mut plan = index
            .removal_plan(&paths(&["a", "", "a", "missing"]), 2)
            .unwrap();
        assert_eq!(plan.rows, [4, 2, 0]);
        assert!(index.remove_step(&mut plan));
        assert_eq!(index.find(&key("d")), Some(4));
        assert!(index.remove_step(&mut plan));
        assert_eq!(index.find(&key("a")), Some(0));
        assert_eq!(index.find(&key("c")), Some(2));
        assert!(index.remove_step(&mut plan));
        assert_eq!(index.find(&key("a")), None);
        assert_eq!(index.find(&key("b")), Some(0));
        assert_eq!(index.find(&key("d")), Some(2));
        assert!(!index.remove_step(&mut plan));
        assert_eq!(index.len(), 3);
    }
    #[test]
    fn obsolete_removal_plans_cannot_remove_new_rows() {
        let mut index = DirectoryIndex::default();
        replace(&mut index, &["a", "b"], 1);
        let mut plan = index.removal_plan(&paths(&["a"]), 1).unwrap();
        replace(&mut index, &["new", "a"], 1);
        assert!(!index.remove_step(&mut plan));
        assert_eq!(index.find(&key("new")), Some(0));
    }
    #[test]
    fn all_removal_subsets_agree_with_linear_rows_at_every_step() {
        for mask in 0..256 {
            let mut index = DirectoryIndex::default();
            let mut rows = paths(&["a", "b", "c", "a", "d", "b", "e", "f"]);
            let mut replacement = index.prepare_replace(rows.clone(), 1).unwrap();
            index.commit_replace(&mut replacement);
            let requested: Vec<_> = rows
                .iter()
                .enumerate()
                .filter(|(i, _)| mask & (1 << i) != 0)
                .map(|(_, p)| p.clone())
                .collect();
            let mut plan = index.removal_plan(&requested, 1).unwrap();
            for row in plan.rows.clone() {
                assert!(index.remove_step(&mut plan));
                rows.remove(row as usize);
                for path in paths(&["a", "b", "c", "d", "e", "f", "missing"]) {
                    assert_eq!(index.find(&path), rows.iter().position(|p| *p == path));
                }
            }
        }
    }
}
