//! Ordered selection rules, independent of Qt and the C ABI.

#![forbid(unsafe_code)]

use std::collections::HashMap;

#[derive(Clone, Debug, Default, PartialEq, Eq)]
pub(super) struct Item {
    pub(super) path: String,
    pub(super) name: String,
}

pub(super) struct Selection {
    rows: Vec<Item>,
    first_row_for_path: HashMap<String, usize>,
    pub(super) selected: Vec<Item>,
    pub(super) selected_files: Vec<String>,
    selected_path: String,
    primary_name: String,
    anchor_path: String,
    pub(super) pending_path: String,
    pub(super) anchor_index: isize,
    published_snapshot: Snapshot,
}

#[derive(Default)]
struct Snapshot {
    file: Vec<u16>,
    files: Vec<Vec<u16>>,
    paths: Vec<Vec<u16>>,
    index: isize,
}

impl Snapshot {
    fn update(
        &mut self,
        file: &[u16],
        files: &[Vec<u16>],
        paths: &[Vec<u16>],
        index: isize,
    ) -> u32 {
        const FILE: u32 = 1;
        const FILES: u32 = 2;
        const PATHS: u32 = 4;
        const INDEX: u32 = 8;
        let mut changed = 0;
        if self.file != file {
            changed |= FILE;
        }
        if self.files != files {
            changed |= FILES;
        }
        if self.paths != paths {
            changed |= PATHS;
        }
        if self.index != index {
            changed |= INDEX;
        }
        self.file = file.to_vec();
        self.files = files.to_vec();
        self.paths = paths.to_vec();
        self.index = index;
        changed
    }
}

impl Default for Selection {
    fn default() -> Self {
        Self {
            rows: Vec::new(),
            first_row_for_path: HashMap::new(),
            selected: Vec::new(),
            selected_files: Vec::new(),
            selected_path: String::new(),
            primary_name: String::new(),
            anchor_path: String::new(),
            pending_path: String::new(),
            anchor_index: -1,
            published_snapshot: Snapshot {
                index: -1,
                ..Snapshot::default()
            },
        }
    }
}

impl Selection {
    pub(super) fn publish_snapshot(
        &mut self,
        file: &[u16],
        files: &[Vec<u16>],
        paths: &[Vec<u16>],
        index: isize,
    ) -> u32 {
        self.published_snapshot.update(file, files, paths, index)
    }
    pub(super) fn set_rows(&mut self, rows: Vec<Item>) {
        self.first_row_for_path.clear();
        for (index, row) in rows.iter().enumerate() {
            // An unresolved row cannot provide the stable identity used for reconciliation.
            if row.path.is_empty() {
                continue;
            }
            self.first_row_for_path
                .entry(row.path.clone())
                .or_insert(index);
        }
        self.rows = rows;
    }

    pub(super) fn index_for_path(&self, path: &str) -> Option<usize> {
        if path.is_empty() {
            None
        } else {
            self.first_row_for_path.get(path).copied()
        }
    }

    pub(super) fn row(&self, index: isize) -> Option<&Item> {
        usize::try_from(index).ok().and_then(|i| self.rows.get(i))
    }

    pub(super) fn selected_file(&self) -> &str {
        &self.primary_name
    }

    #[cfg(test)]
    pub(super) fn selected_paths(&self) -> impl Iterator<Item = &str> {
        self.selected.iter().map(|item| item.path.as_str())
    }

    #[cfg(test)]
    pub(super) fn selected_names(&self) -> impl Iterator<Item = &str> {
        self.selected_files.iter().map(String::as_str)
    }

    pub(super) fn is_selected_name(&self, name: &str) -> bool {
        !name.is_empty()
            && self
                .selected_files
                .iter()
                .any(|selected_name| selected_name == name)
    }

    pub(super) fn is_selected_path(&self, path: &str) -> bool {
        !path.is_empty() && self.selected.iter().any(|item| item.path == path)
    }

    pub(super) fn clear(&mut self) {
        self.selected.clear();
        self.selected_files.clear();
        self.selected_path.clear();
        self.primary_name.clear();
        self.anchor_path.clear();
        self.anchor_index = -1;
    }

    pub(super) fn select_all(&mut self) {
        self.selected = self.rows.clone();
        self.selected_files = self.rows.iter().map(|item| item.name.clone()).collect();
        if let Some(last) = self.selected.last() {
            self.selected_path.clone_from(&last.path);
            self.primary_name.clone_from(&last.name);
        } else {
            self.selected_path.clear();
            self.primary_name.clear();
        }
        // Legacy select-all keeps the previous anchor and index.
    }

    pub(super) fn select_by_name(&mut self, name: &str) {
        if name.is_empty() {
            return;
        }
        let index = self.rows.iter().position(|item| item.name == name);
        let item = index.map_or_else(
            || Item {
                name: name.to_owned(),
                path: String::new(),
            },
            |i| self.rows[i].clone(),
        );
        self.set_one(item, index.map_or(-1, |i| i as isize));
    }

    pub(super) fn select_by_path(&mut self, path: &str) {
        let Some(index) = self.index_for_path(path) else {
            return;
        };
        self.set_one(self.rows[index].clone(), index as isize);
    }

    pub(super) fn select_when_available(&mut self, path: &str) {
        if !path.is_empty() {
            self.pending_path = path.to_owned();
            self.apply_pending();
        }
    }

    fn apply_pending(&mut self) -> bool {
        let Some(index) = self.index_for_path(&self.pending_path) else {
            return false;
        };
        self.pending_path.clear();
        self.set_one(self.rows[index].clone(), index as isize);
        true
    }

    pub(super) fn set_one(&mut self, item: Item, anchor_index: isize) {
        self.selected.clear();
        self.selected.push(item.clone());
        self.selected_files.clear();
        self.selected_files.push(item.name.clone());
        self.selected_path.clone_from(&item.path);
        self.primary_name.clone_from(&item.name);
        self.anchor_path = item.path;
        self.anchor_index = anchor_index;
    }

    pub(super) fn remove_paths(&mut self, paths: &[String]) {
        if paths.is_empty() || self.selected.is_empty() {
            return;
        }
        let mut remaining_paths = Vec::new();
        let mut remaining_names = Vec::new();
        for item in &self.selected {
            if paths.iter().any(|path| path == &item.path) {
                continue;
            }
            remaining_paths.push(Item {
                path: item.path.clone(),
                name: String::new(),
            });
            if let Some(index) = self.index_for_path(&item.path) {
                remaining_names.push(self.rows[index].name.clone());
            }
        }
        self.selected = remaining_paths;
        self.selected_files = remaining_names;
        let Some(last) = self.selected.last() else {
            self.selected_path.clear();
            self.anchor_path.clear();
            self.anchor_index = -1;
            self.primary_name.clear();
            return;
        };
        self.selected_path.clone_from(&last.path);
        self.anchor_path.clone_from(&last.path);
        self.anchor_index = self.index_for_path(&last.path).map_or(-1, |i| i as isize);
        self.primary_name = self.selected_files.last().cloned().unwrap_or_default();
    }

    pub(super) fn prepare_drag(&mut self, name: &str, index: isize) {
        if name.is_empty() {
            return;
        }
        let path = self.row(index).map_or("", |item| item.path.as_str());
        if !path.is_empty() && self.is_selected_path(path) {
            return;
        }
        self.select(name, index, false, false, false);
    }

    pub(super) fn select(
        &mut self,
        name: &str,
        index: isize,
        ctrl: bool,
        shift: bool,
        preserve: bool,
    ) {
        if name.is_empty() {
            return;
        }
        let path = self
            .row(index)
            .map_or("", |item| item.path.as_str())
            .to_owned();
        if preserve && self.is_selected_path(&path) {
            return;
        }
        if !ctrl && !shift {
            self.set_one(
                Item {
                    path,
                    name: name.to_owned(),
                },
                index,
            );
            return;
        }
        if ctrl {
            let selected_index = if path.is_empty() {
                self.selected_files
                    .iter()
                    .position(|selected_name| selected_name == name)
            } else {
                self.selected.iter().position(|item| item.path == path)
            };
            if let Some(selected_index) = selected_index {
                self.selected.remove(selected_index);
                if selected_index < self.selected_files.len() {
                    self.selected_files.remove(selected_index);
                }
                self.selected_path = self
                    .selected
                    .last()
                    .map_or_else(String::new, |item| item.path.clone());
                self.primary_name = self.selected_files.last().cloned().unwrap_or_default();
            } else {
                self.selected.push(Item {
                    path: path.clone(),
                    name: name.to_owned(),
                });
                self.selected_files.push(name.to_owned());
                self.selected_path.clone_from(&path);
                self.primary_name = name.to_owned();
            }
            self.anchor_path = path;
            self.anchor_index = index;
            return;
        }
        if shift
            && self.anchor_index >= 0
            && index >= 0
            && (self.anchor_index as usize) < self.rows.len()
            && (index as usize) < self.rows.len()
        {
            let minimum = self.anchor_index.min(index);
            let maximum = self.anchor_index.max(index);
            self.selected.clear();
            self.selected_files.clear();
            for row_index in minimum..=maximum {
                if let Some(row) = self.row(row_index).cloned() {
                    self.selected_files.push(row.name.clone());
                    self.selected.push(row);
                }
            }
            self.selected_path = path;
            self.primary_name = name.to_owned();
        }
    }

    pub(super) fn reconcile(&mut self) {
        if self.apply_pending() {
            return;
        }
        if self.selected.is_empty() {
            if !self.selected_path.is_empty() || self.anchor_index != -1 {
                self.clear();
            }
            return;
        }
        let rows = &self.rows;
        let first_row_for_path = &self.first_row_for_path;
        self.selected.retain_mut(|item| {
            let Some(index) = first_row_for_path.get(&item.path).copied() else {
                return false;
            };
            item.name.clone_from(&rows[index].name);
            true
        });
        self.selected_files = self.selected.iter().map(|item| item.name.clone()).collect();
        if self.index_for_path(&self.selected_path).is_none() {
            self.selected_path = self
                .selected
                .last()
                .map_or_else(String::new, |item| item.path.clone());
        }
        self.primary_name = self
            .index_for_path(&self.selected_path)
            .map_or_else(String::new, |index| self.rows[index].name.clone());
        if let Some(index) = self.index_for_path(&self.anchor_path) {
            self.anchor_index = index as isize;
        } else {
            self.anchor_path.clear();
            self.anchor_index = -1;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn state(rows: &[(&str, &str)]) -> Selection {
        let mut selection = Selection::default();
        selection.set_rows(
            rows.iter()
                .map(|(name, path)| Item {
                    name: (*name).into(),
                    path: (*path).into(),
                })
                .collect(),
        );
        selection
    }

    #[test]
    fn published_snapshot_compares_and_commits_every_field() {
        let mut state = Selection::default();
        assert_eq!(state.publish_snapshot(&[], &[], &[], -1), 0);
        assert_eq!(
            state.publish_snapshot(&[111], &[vec![111]], &[vec![47, 111]], 0),
            15
        );
        assert_eq!(
            state.publish_snapshot(&[111], &[vec![111]], &[vec![47, 111]], 0),
            0
        );
        assert_eq!(
            state.publish_snapshot(&[116], &[vec![116]], &[vec![47, 116]], 1),
            15
        );
        assert_eq!(
            state.publish_snapshot(&[116], &[vec![116]], &[vec![47, 116]], 1),
            0
        );
        assert_eq!(
            state.publish_snapshot(&[0xd800], &[vec![0xd800]], &[], 1),
            7
        );
        assert_eq!(state.publish_snapshot(&[63], &[vec![63]], &[], 1), 3);
    }

    #[test]
    fn ctrl_toggle_preserves_insertion_order_and_primary_fallback() {
        let mut state = state(&[("one", "/one"), ("two", "/two"), ("three", "/three")]);
        state.select("one", 0, false, false, false);
        state.select("three", 2, true, false, false);
        assert_eq!(
            state.selected_paths().collect::<Vec<_>>(),
            ["/one", "/three"]
        );
        state.select("one", 0, true, false, false);
        assert_eq!(state.selected_paths().collect::<Vec<_>>(), ["/three"]);
        assert_eq!(state.selected_file(), "three");
    }

    #[test]
    fn shift_uses_stable_anchor_and_row_order() {
        let mut state = state(&[("一.txt", "/一"), ("two", "/two"), ("three", "/three")]);
        state.select("three", 2, false, false, false);
        state.select("一.txt", 0, false, true, false);
        assert_eq!(
            state.selected_paths().collect::<Vec<_>>(),
            ["/一", "/two", "/three"]
        );
        assert_eq!(state.selected_file(), "一.txt");
        assert_eq!(state.anchor_index, 2);
    }

    #[test]
    fn select_all_keeps_the_anchor_and_ctrl_wins_over_shift() {
        let mut state = state(&[("one", "/one"), ("two", "/two"), ("three", "/three")]);
        state.select("two", 1, false, false, false);
        state.select_all();
        assert_eq!(state.anchor_index, 1);
        assert_eq!(state.selected_file(), "three");
        state.select("one", 0, false, true, false);
        assert_eq!(state.selected_paths().collect::<Vec<_>>(), ["/one", "/two"]);
        state.select("three", 2, true, true, false);
        assert_eq!(
            state.selected_paths().collect::<Vec<_>>(),
            ["/one", "/two", "/three"]
        );
        assert_eq!(state.anchor_index, 2);
    }

    #[test]
    fn removal_reanchors_to_last_survivor_and_drag_preserves_multiselection() {
        let mut state = state(&[("one", "/one"), ("two", "/two"), ("three", "/three")]);
        state.select("one", 0, false, false, false);
        state.select("two", 1, true, false, false);
        state.prepare_drag("one", 0);
        assert_eq!(state.selected_paths().collect::<Vec<_>>(), ["/one", "/two"]);
        state.remove_paths(&["/two".into()]);
        assert_eq!(state.anchor_index, 0);
        assert_eq!(state.selected_file(), "one");
        state.prepare_drag("three", 2);
        assert_eq!(state.selected_paths().collect::<Vec<_>>(), ["/three"]);
    }

    #[test]
    fn fresh_state_has_no_anchor_and_ignores_shift_without_one() {
        let mut state = state(&[("one", "/one"), ("two", "/two")]);
        assert_eq!(state.anchor_index, -1);
        state.select("two", 1, false, true, false);
        assert!(state.selected.is_empty());
        assert_eq!(state.anchor_index, -1);
    }

    #[test]
    fn shift_keeps_event_name_as_primary_while_rows_keep_model_names() {
        let mut state = state(&[("one", "/one"), ("two", "/two")]);
        state.select("anchor-event-name", 0, false, false, false);
        state.select("stale-event-name", 1, false, true, false);
        assert_eq!(state.selected_names().collect::<Vec<_>>(), ["one", "two"]);
        assert_eq!(state.selected_file(), "stale-event-name");
    }

    #[test]
    fn reconcile_uses_paths_after_reorder_and_rename() {
        let mut state = state(&[("one", "/one"), ("two", "/two")]);
        state.select("two", 1, false, false, false);
        state.set_rows(vec![
            Item {
                name: "renamed".into(),
                path: "/two".into(),
            },
            Item {
                name: "one".into(),
                path: "/one".into(),
            },
        ]);
        state.reconcile();
        assert_eq!(state.selected_file(), "renamed");
        assert_eq!(state.anchor_index, 0);
    }

    #[test]
    fn duplicate_names_remain_distinct_by_path() {
        let mut state = state(&[
            ("report.txt", "/one/report.txt"),
            ("report.txt", "/two/report.txt"),
        ]);
        state.select_by_path("/two/report.txt");
        assert_eq!(
            state.selected_paths().collect::<Vec<_>>(),
            ["/two/report.txt"]
        );
    }

    #[test]
    fn empty_rows_and_unknown_name_keep_legacy_name_selection() {
        let mut state = Selection::default();
        state.select_by_name("unlisted");
        assert_eq!(state.selected_names().collect::<Vec<_>>(), ["unlisted"]);
        assert_eq!(state.selected_paths().collect::<Vec<_>>(), [""]);
        state.set_rows(Vec::new());
        state.reconcile();
        assert_eq!(state.selected_names().count(), 0);
    }

    #[test]
    fn removing_paths_preserves_legacy_unknown_empty_path_shape() {
        let mut state = Selection::default();
        state.select_by_name("unlisted");
        state.remove_paths(&["/another".into()]);
        assert_eq!(state.selected_paths().collect::<Vec<_>>(), [""]);
        assert_eq!(state.selected_names().count(), 0);
        assert_eq!(state.selected_file(), "");
    }

    #[test]
    fn reconcile_discards_empty_paths_even_if_a_row_has_no_path() {
        let mut state = state(&[("unresolved", "")]);
        state.select_by_name("unresolved");
        state.reconcile();
        assert!(state.selected.is_empty());
        assert!(state.selected_file().is_empty());
        assert_eq!(state.anchor_index, -1);
    }
}
