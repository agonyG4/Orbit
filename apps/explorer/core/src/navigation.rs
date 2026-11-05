//! Pure navigation, tab, and per-tab history state for Explorer.

#[derive(Clone, Default, Debug, PartialEq)]
pub struct Tab {
    pub id: i32,
    pub path: String,
    pub history: Vec<String>,
    pub history_index: i32,
}

#[derive(Clone, Debug, PartialEq)]
pub struct Snapshot {
    pub path: String,
    pub history: Vec<String>,
    pub history_index: i32,
    pub tabs: Vec<Tab>,
    pub active_index: i32,
    pub epoch: u64,
}

impl Default for Snapshot {
    fn default() -> Self {
        Self {
            path: String::new(),
            history: Vec::new(),
            history_index: -1,
            tabs: Vec::new(),
            active_index: 0,
            epoch: 0,
        }
    }
}

#[derive(Clone, Copy, Debug, PartialEq)]
#[repr(i32)]
pub enum Effect {
    CancelRequest = 0,
    ClearSearch = 1,
    TabsChanged = 2,
    ActiveChanged = 3,
    HistoryChanged = 4,
    PathChanged = 5,
    List = 6,
}

pub enum Action {
    Navigate(String),
    Back,
    Forward,
    CreateTab(String),
    CloseTab(i32),
    SwitchTab(i32),
    MoveTab(i32, i32),
    CloseById(i32),
    SwitchById(i32),
    InvalidateDispatch,
}

#[derive(Clone, Debug)]
pub struct Navigation {
    snapshot: Snapshot,
    next_tab_id: Option<i32>,
}

impl Default for Navigation {
    fn default() -> Self {
        Self::new()
    }
}

impl Navigation {
    pub fn new() -> Self {
        Self {
            snapshot: Snapshot::default(),
            next_tab_id: Some(1),
        }
    }

    pub fn snapshot(&self) -> &Snapshot {
        &self.snapshot
    }

    pub fn tab_index_by_id(&self, id: i32) -> i32 {
        self.snapshot
            .tabs
            .iter()
            .position(|tab| tab.id == id)
            .map_or(-1, |i| i as i32)
    }

    pub fn apply(&mut self, action: Action) -> Vec<Effect> {
        use Action::*;
        match action {
            InvalidateDispatch => {
                self.snapshot.epoch = self.snapshot.epoch.wrapping_add(1);
                Vec::new()
            }
            Navigate(path) => self.navigate(path),
            Back => self.step_history(-1),
            Forward => self.step_history(1),
            CreateTab(path) => self.create_tab(path),
            CloseTab(index) => self.close_tab(index),
            CloseById(id) => self.close_tab(self.tab_index_by_id(id)),
            SwitchTab(index) => self.switch_tab(index),
            SwitchById(id) => self.switch_tab(self.tab_index_by_id(id)),
            MoveTab(from, to) => self.move_tab(from, to),
        }
    }

    fn commit_list(&mut self, effects: Vec<Effect>) -> Vec<Effect> {
        self.snapshot.epoch = self.snapshot.epoch.wrapping_add(1);
        effects
    }

    fn path_effect(&self, path: &str, effects: &mut Vec<Effect>) {
        if self.snapshot.path != path {
            effects.push(Effect::PathChanged);
        }
    }

    fn sync_active(&mut self) {
        if let Some(tab) = self
            .snapshot
            .tabs
            .get_mut(self.snapshot.active_index as usize)
        {
            tab.path = self.snapshot.path.clone();
            tab.history = self.snapshot.history.clone();
            tab.history_index = self.snapshot.history_index;
        }
    }

    fn restore_active(&mut self, effects: &mut Vec<Effect>) {
        let tab = &self.snapshot.tabs[self.snapshot.active_index as usize];
        self.snapshot.path = tab.path.clone();
        self.snapshot.history = tab.history.clone();
        self.snapshot.history_index = tab.history_index;
        effects.push(Effect::HistoryChanged);
    }

    fn navigate(&mut self, path: String) -> Vec<Effect> {
        if path.is_empty() || (path == self.snapshot.path && self.snapshot.history_index >= 0) {
            return Vec::new();
        }
        let mut e = vec![Effect::CancelRequest, Effect::ClearSearch];
        if self.snapshot.tabs.is_empty() {
            let Some(id) = self.allocate_id() else {
                return Vec::new();
            };
            self.snapshot.tabs.push(Tab {
                id,
                path: path.clone(),
                history: vec![path.clone()],
                history_index: 0,
            });
            self.snapshot.active_index = 0;
            e.extend([
                Effect::TabsChanged,
                Effect::ActiveChanged,
                Effect::HistoryChanged,
            ]);
            self.snapshot.history = vec![path.clone()];
            self.snapshot.history_index = 0;
        } else {
            self.snapshot
                .history
                .truncate((self.snapshot.history_index + 1).max(0) as usize);
            self.snapshot.history.push(path.clone());
            self.snapshot.history_index = self.snapshot.history.len() as i32 - 1;
            e.push(Effect::HistoryChanged);
        }
        self.path_effect(&path, &mut e);
        self.snapshot.path = path;
        self.sync_active();
        e.push(Effect::List);
        self.commit_list(e)
    }

    fn step_history(&mut self, delta: i32) -> Vec<Effect> {
        let next = self.snapshot.history_index + delta;
        if next < 0 || next as usize >= self.snapshot.history.len() {
            return Vec::new();
        }
        let mut e = vec![
            Effect::CancelRequest,
            Effect::ClearSearch,
            Effect::HistoryChanged,
        ];
        self.snapshot.history_index = next;
        let path = self.snapshot.history[next as usize].clone();
        self.path_effect(&path, &mut e);
        self.snapshot.path = path;
        self.sync_active();
        e.push(Effect::List);
        self.commit_list(e)
    }

    fn create_tab(&mut self, path: String) -> Vec<Effect> {
        let path = if path.is_empty() {
            self.snapshot.path.clone()
        } else {
            path
        };
        if path.is_empty() {
            return Vec::new();
        }
        let Some(id) = self.allocate_id() else {
            return Vec::new();
        };
        let mut e = vec![Effect::CancelRequest, Effect::ClearSearch];
        self.sync_active();
        self.snapshot.tabs.push(Tab {
            id,
            path: path.clone(),
            history: vec![path.clone()],
            history_index: 0,
        });
        self.snapshot.active_index = self.snapshot.tabs.len() as i32 - 1;
        e.extend([Effect::TabsChanged, Effect::ActiveChanged]);
        self.path_effect(&path, &mut e);
        self.snapshot.path = path;
        self.snapshot.history = vec![self.snapshot.path.clone()];
        self.snapshot.history_index = 0;
        e.extend([Effect::HistoryChanged, Effect::List]);
        self.commit_list(e)
    }

    fn close_tab(&mut self, index: i32) -> Vec<Effect> {
        let len = self.snapshot.tabs.len();
        if index < 0 || index as usize >= len || len <= 1 {
            return Vec::new();
        }
        let active = self.snapshot.active_index;
        self.snapshot.tabs.remove(index as usize);
        let mut e = vec![Effect::TabsChanged];
        if index != active {
            if index < active {
                self.snapshot.active_index -= 1;
                e.push(Effect::ActiveChanged);
            }
            return e;
        }
        e.extend([Effect::CancelRequest, Effect::ClearSearch]);
        self.snapshot.active_index = index.min(self.snapshot.tabs.len() as i32 - 1);
        e.push(Effect::ActiveChanged);
        let old_path = self.snapshot.path.clone();
        if old_path != self.snapshot.tabs[self.snapshot.active_index as usize].path {
            e.push(Effect::PathChanged);
        }
        self.restore_active(&mut e);
        e.push(Effect::List);
        self.commit_list(e)
    }

    fn switch_tab(&mut self, index: i32) -> Vec<Effect> {
        let len = self.snapshot.tabs.len() as i32;
        if index < 0 || index >= len || index == self.snapshot.active_index {
            return Vec::new();
        }
        self.sync_active();
        let mut e = vec![Effect::CancelRequest, Effect::ClearSearch];
        self.snapshot.active_index = index;
        e.push(Effect::ActiveChanged);
        let old_path = self.snapshot.path.clone();
        if old_path != self.snapshot.tabs[index as usize].path {
            e.push(Effect::PathChanged);
        }
        self.restore_active(&mut e);
        e.push(Effect::List);
        self.commit_list(e)
    }

    fn move_tab(&mut self, from: i32, to: i32) -> Vec<Effect> {
        let len = self.snapshot.tabs.len() as i32;
        if from < 0 || from >= len || to < 0 || to >= len || from == to {
            return Vec::new();
        }
        let active_id = self.snapshot.tabs[self.snapshot.active_index as usize].id;
        let tab = self.snapshot.tabs.remove(from as usize);
        self.snapshot.tabs.insert(to as usize, tab);
        self.snapshot.active_index = self.tab_index_by_id(active_id);
        vec![Effect::TabsChanged, Effect::ActiveChanged]
    }

    fn allocate_id(&mut self) -> Option<i32> {
        let id = self.next_tab_id?;
        self.next_tab_id = id.checked_add(1);
        Some(id)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn apply(n: &mut Navigation, a: Action) -> Vec<Effect> {
        n.apply(a)
    }
    fn nav(n: &mut Navigation, p: &str) {
        apply(n, Action::Navigate(p.into()));
    }

    #[test]
    fn startup_noops_and_literal_paths() {
        let mut n = Navigation::new();
        assert_eq!(n.snapshot(), &Snapshot::default());
        assert!(apply(&mut n, Action::Back).is_empty());
        assert!(apply(&mut n, Action::Navigate(String::new())).is_empty());
        let literal = "recent://☃\u{feff}";
        nav(&mut n, literal);
        assert_eq!(n.snapshot().path, literal);
        let before = n.snapshot().clone();
        nav(&mut n, literal);
        assert_eq!(n.snapshot(), &before);
        nav(&mut n, "  relative/../path  ");
        assert_eq!(n.snapshot().path, "  relative/../path  ");
    }

    #[test]
    fn branch_navigation_truncates_forward_history() {
        let mut n = Navigation::new();
        for p in ["A", "B", "C"] {
            nav(&mut n, p);
        }
        apply(&mut n, Action::Back);
        nav(&mut n, "D");
        assert_eq!(n.snapshot().history, ["A", "B", "D"]);
        assert_eq!(n.snapshot().history_index, 2);
    }

    #[test]
    fn tabs_keep_independent_history_and_stable_ids() {
        let mut n = Navigation::new();
        nav(&mut n, "A");
        let first_id = n.snapshot().tabs[0].id;
        nav(&mut n, "B");
        apply(&mut n, Action::CreateTab("X".into()));
        let second_id = n.snapshot().tabs[1].id;
        nav(&mut n, "Y");
        apply(&mut n, Action::SwitchById(first_id));
        assert_eq!(n.snapshot().history, ["A", "B"]);
        apply(&mut n, Action::MoveTab(0, 1));
        assert_eq!(n.tab_index_by_id(first_id), 1);
        apply(&mut n, Action::CloseById(second_id));
        assert_eq!(n.tab_index_by_id(second_id), -1);
        assert_eq!(n.tab_index_by_id(first_id), 0);
    }

    #[test]
    fn effects_and_epoch_for_navigation_vs_reorder_and_inactive_close() {
        let mut n = Navigation::new();
        let first = apply(&mut n, Action::Navigate("A".into()));
        assert_eq!(
            first,
            [
                Effect::CancelRequest,
                Effect::ClearSearch,
                Effect::TabsChanged,
                Effect::ActiveChanged,
                Effect::HistoryChanged,
                Effect::PathChanged,
                Effect::List
            ]
        );
        apply(&mut n, Action::CreateTab("B".into()));
        let epoch = n.snapshot().epoch;
        assert_eq!(
            apply(&mut n, Action::MoveTab(0, 1)),
            [Effect::TabsChanged, Effect::ActiveChanged]
        );
        assert_eq!(n.snapshot().epoch, epoch);
        let inactive = 1 - n.snapshot().active_index;
        let effects = apply(&mut n, Action::CloseTab(inactive));
        assert_eq!(effects, [Effect::TabsChanged]);
        assert_eq!(n.snapshot().epoch, epoch);
        assert!(apply(&mut n, Action::InvalidateDispatch).is_empty());
        assert_eq!(n.snapshot().epoch, epoch + 1);
    }

    #[test]
    fn close_active_left_right_and_last_guard() {
        for (active_index, closed_index, expected_path, expected_active) in
            [(0, 0, "B", 0), (1, 1, "C", 1), (2, 2, "B", 1)]
        {
            let mut n = Navigation::new();
            for p in ["A", "B", "C"] {
                apply(&mut n, Action::CreateTab(p.into()));
            }
            apply(&mut n, Action::SwitchTab(active_index));
            let epoch = n.snapshot().epoch;
            let effects = apply(&mut n, Action::CloseTab(closed_index));
            assert_eq!(n.snapshot().path, expected_path);
            assert_eq!(n.snapshot().active_index, expected_active);
            assert_eq!(n.snapshot().epoch, epoch + 1);
            assert_eq!(
                effects,
                [
                    Effect::TabsChanged,
                    Effect::CancelRequest,
                    Effect::ClearSearch,
                    Effect::ActiveChanged,
                    Effect::PathChanged,
                    Effect::HistoryChanged,
                    Effect::List,
                ]
            );
        }
        let mut n = Navigation::new();
        nav(&mut n, "A");
        assert!(apply(&mut n, Action::CloseTab(0)).is_empty());
        assert_eq!(n.snapshot().tabs.len(), 1);
    }

    #[test]
    fn closing_inactive_tab_to_left_shifts_active_index_without_canceling_dispatch() {
        let mut n = Navigation::new();
        for p in ["A", "B", "C"] {
            apply(&mut n, Action::CreateTab(p.into()));
        }
        apply(&mut n, Action::SwitchTab(2));
        let epoch = n.snapshot().epoch;
        assert_eq!(
            apply(&mut n, Action::CloseTab(0)),
            [Effect::TabsChanged, Effect::ActiveChanged]
        );
        assert_eq!(n.snapshot().active_index, 1);
        assert_eq!(n.snapshot().path, "C");
        assert_eq!(n.snapshot().epoch, epoch);
    }

    #[test]
    fn switching_tabs_with_same_path_restores_their_own_history() {
        let mut n = Navigation::new();
        nav(&mut n, "same");
        nav(&mut n, "first-history");
        apply(&mut n, Action::Back);
        apply(&mut n, Action::CreateTab("same".into()));
        nav(&mut n, "second-history");
        apply(&mut n, Action::Back);
        assert_eq!(n.snapshot().path, "same");
        let effects = apply(&mut n, Action::SwitchTab(0));
        assert_eq!(n.snapshot().path, "same");
        assert_eq!(n.snapshot().history, ["same", "first-history"]);
        assert_eq!(
            effects,
            [
                Effect::CancelRequest,
                Effect::ClearSearch,
                Effect::ActiveChanged,
                Effect::HistoryChanged,
                Effect::List,
            ]
        );
    }

    #[test]
    fn reordering_preserves_each_branch_history() {
        let mut n = Navigation::new();
        nav(&mut n, "A");
        nav(&mut n, "B");
        apply(&mut n, Action::CreateTab("X".into()));
        nav(&mut n, "Y");
        apply(&mut n, Action::MoveTab(1, 0));
        apply(&mut n, Action::SwitchById(1));
        assert_eq!(n.snapshot().history, ["A", "B"]);
        apply(&mut n, Action::SwitchById(2));
        assert_eq!(n.snapshot().history, ["X", "Y"]);
    }

    #[test]
    fn invalid_indices_and_operation_sequence_preserve_invariants() {
        fn check(n: &Navigation) {
            let s = n.snapshot();
            let mut ids: Vec<i32> = s.tabs.iter().map(|t| t.id).collect();
            ids.sort_unstable();
            ids.dedup();
            assert_eq!(ids.len(), s.tabs.len());
            if s.tabs.is_empty() {
                assert_eq!(s.active_index, 0);
                assert_eq!(s.history_index, -1);
            } else {
                assert!((0..s.tabs.len() as i32).contains(&s.active_index));
                let active = &s.tabs[s.active_index as usize];
                assert_eq!(s.path, active.path);
                assert_eq!(s.history, active.history);
                assert_eq!(s.history_index, active.history_index);
                assert!(s.history_index >= 0 && (s.history_index as usize) < s.history.len());
            }
        }

        let mut n = Navigation::new();
        for action in [
            Action::SwitchTab(-1),
            Action::CloseTab(0),
            Action::MoveTab(0, 1),
            Action::Navigate("A".into()),
            Action::Navigate("B".into()),
            Action::Back,
            Action::CreateTab("relative".into()),
            Action::Navigate("C".into()),
            Action::MoveTab(0, 1),
            Action::SwitchTab(0),
            Action::Forward,
            Action::CloseTab(1),
            Action::SwitchTab(0),
        ] {
            apply(&mut n, action);
            check(&n);
        }
        assert!(apply(&mut n, Action::SwitchTab(99)).is_empty());
        assert!(apply(&mut n, Action::CloseById(i32::MIN)).is_empty());
    }

    #[test]
    fn move_preserves_active_id_and_id_overflow_is_safe() {
        let mut n = Navigation::new();
        for p in ["A", "B", "C"] {
            apply(&mut n, Action::CreateTab(p.into()));
        }
        apply(&mut n, Action::SwitchTab(1));
        let id = n.snapshot().tabs[1].id;
        apply(&mut n, Action::MoveTab(1, 0));
        assert_eq!(n.snapshot().tabs[n.snapshot().active_index as usize].id, id);
        n.next_tab_id = Some(i32::MAX);
        assert!(!apply(&mut n, Action::CreateTab("D".into())).is_empty());
        let count = n.snapshot().tabs.len();
        assert!(apply(&mut n, Action::CreateTab("E".into())).is_empty());
        assert_eq!(n.snapshot().tabs.len(), count);
    }
}
