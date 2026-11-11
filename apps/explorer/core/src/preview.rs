//! Thumbnail scheduling policy. Time and model rows are supplied by the Qt adapter.
use std::collections::{HashMap, VecDeque};

#[derive(Clone, Default, Debug)]
pub struct Entry {
    pub path: String,
    pub modified: i64,
    pub size: i64,
    pub url: String,
    pub has_url: bool,
    pub tier: String,
    pub remote: bool,
    pub directory: bool,
    pub broken: bool,
    pub limited: bool,
}
impl Entry {
    fn eligible(&self) -> bool {
        !self.path.is_empty() && !self.remote && !self.directory && !self.broken && !self.limited
    }
    fn version(&self) -> String {
        format!("{}:{}", self.modified, self.size)
    }
}
#[derive(Clone, Debug)]
pub struct Intent {
    pub path: String,
    pub target: i32,
}
#[derive(Clone, Debug)]
pub struct Batch {
    pub ticket: u64,
    pub generation: u64,
    epoch: u64,
    pub target: i32,
    pub intents: Vec<Intent>,
    pub selected: bool,
}
#[derive(Clone)]
struct Applied {
    version: String,
    target: i32,
    url: String,
}
#[derive(Clone)]
struct Deferred {
    version: String,
    deadline: i64,
    intent: Intent,
    selected: bool,
}
#[derive(Default, Debug)]
pub struct Timers {
    // None leaves a timer alone; Some(-1) stops it; other values start it.
    pub dispatch: Option<i32>,
    pub retry: Option<i32>,
}
#[derive(Clone)]
pub struct Update {
    generation: u64,
    epoch: u64,
    selected: bool,
    pub entry: Entry,
    pub url: String,
    pub target: i32,
}
pub struct Item<'a> {
    pub path: &'a str,
    pub version: &'a str,
    pub status: &'a str,
    pub url: &'a str,
    pub tier: &'a str,
    pub local_valid: bool,
    pub retryable: bool,
    pub retry_after: i32,
}
pub struct Preview {
    pub generation: u64,
    pub remote: bool,
    pub enabled: bool,
    epoch: u64,
    next_ticket: u64,
    queue: VecDeque<Intent>,
    selected: Option<Intent>,
    pub selected_path: String,
    pub visible: Option<(i32, i32, i32)>,
    in_flight: HashMap<u64, Batch>,
    request_tickets: HashMap<u64, u64>,
    applied: HashMap<String, Applied>,
    blocked: HashMap<String, String>,
    deferred: HashMap<String, Deferred>,
}
impl Default for Preview {
    fn default() -> Self {
        Self {
            generation: 0,
            remote: false,
            enabled: true,
            epoch: 0,
            next_ticket: 0,
            queue: VecDeque::new(),
            selected: None,
            selected_path: String::new(),
            visible: None,
            in_flight: HashMap::new(),
            request_tickets: HashMap::new(),
            applied: HashMap::new(),
            blocked: HashMap::new(),
            deferred: HashMap::new(),
        }
    }
}
fn tier_pixels(tier: &str, fallback: i32) -> i32 {
    crate::thumbnail_work::preview_tier_pixels(tier.as_bytes())
        .filter(|&pixels| pixels != 0)
        .map_or(fallback, i32::from)
}
pub fn direct_image(path: &str) -> bool {
    path.rsplit_once('.').is_some_and(|(_, ext)| {
        [
            "jpg", "jpeg", "png", "gif", "bmp", "webp", "svg", "avif", "heic", "heif", "tiff",
            "tif",
        ]
        .iter()
        .any(|candidate| ext.eq_ignore_ascii_case(candidate))
    })
}

/// Selects the preview source after applying the eligibility and precedence rules.
/// Returns 0 for no preview, 1 for a backend URL, and 2 for a direct image URL.
pub fn preview_kind(
    remote: bool,
    directory: bool,
    broken: bool,
    has_backend_url: bool,
    path: &str,
) -> i32 {
    if !crate::thumbnail_work::explorer_thumbnail_preview_allowed(remote, directory, broken) {
        0
    } else if has_backend_url {
        1
    } else if direct_image(path) {
        2
    } else {
        0
    }
}
pub fn visible_range(first: i32, last: i32, count: usize) -> std::ops::Range<usize> {
    if last < first || last < 0 {
        return 0..0;
    }
    let start = (first.max(0) as usize).min(count);
    let end = (last as usize + 1).min(count);
    start..end
}

impl Preview {
    pub fn can_apply(&self, generation: u64, valid_url: bool) -> bool {
        !self.remote && self.generation == generation && valid_url
    }

    pub fn pending(&self) -> bool {
        !self.in_flight.is_empty() || !self.queue.is_empty() || self.selected.is_some()
    }
    pub fn queued_paths(&self) -> Vec<String> {
        self.queue.iter().map(|i| i.path.clone()).collect()
    }
    fn clear_queue(&mut self) {
        self.queue.clear();
        self.selected = None;
        self.selected_path.clear();
    }
    pub fn begin(&mut self, generation: u64, remote: bool) -> Timers {
        self.generation = generation;
        self.epoch = self.epoch.wrapping_add(1);
        self.remote = remote;
        self.clear_queue();
        self.applied.clear();
        self.blocked.clear();
        self.deferred.clear();
        self.visible = None;
        // Old requests keep the transport busy, but cannot hydrate the new generation.
        Timers {
            dispatch: Some(-1),
            retry: Some(-1),
        }
    }
    pub fn enable(&mut self, enabled: bool) -> Timers {
        if self.enabled == enabled {
            return Timers::default();
        }
        self.enabled = enabled;
        if enabled {
            Timers::default()
        } else {
            self.clear_queue();
            Timers {
                dispatch: Some(-1),
                retry: Some(-1),
            }
        }
    }
    fn covering(&self, path: &str, target: i32) -> bool {
        self.in_flight.values().any(|b| {
            b.generation == self.generation
                && b.epoch == self.epoch
                && b.target >= target
                && b.intents.iter().any(|i| i.path == path)
        })
    }
    fn suppressed(&mut self, entry: &Entry, target: i32, now: i64) -> bool {
        let version = entry.version();
        if let Some(applied) = self.applied.get(&entry.path) {
            if applied.version != version || applied.url != entry.url {
                self.applied.remove(&entry.path);
            } else if applied.target >= target {
                return true;
            }
        }
        if !self.applied.contains_key(&entry.path)
            && entry.has_url
            && entry.tier != "direct"
            && tier_pixels(&entry.tier, 0) >= target
        {
            return true;
        }
        if let Some(blocked) = self.blocked.get(&entry.path) {
            if *blocked == version {
                return true;
            }
            self.blocked.remove(&entry.path);
        }
        if let Some(deferred) = self.deferred.get(&entry.path) {
            if deferred.version == version {
                return deferred.deadline > now;
            }
            self.deferred.remove(&entry.path);
        }
        false
    }
    fn can_queue(&mut self, entry: &Entry, target: i32, now: i64) -> bool {
        entry.eligible()
            && !self.suppressed(entry, target, now)
            && !self.covering(&entry.path, target)
    }
    fn schedule(&self, timers: &mut Timers, delay: i32) {
        if !self.remote && ((self.enabled && !self.queue.is_empty()) || self.selected.is_some()) {
            timers.dispatch = Some(delay);
        }
    }
    fn arm(&self, timers: &mut Timers, now: i64) {
        timers.retry = Some(if self.remote {
            -1
        } else {
            self.deferred
                .values()
                .filter(|d| (self.enabled || d.selected) && d.deadline > now)
                .map(|d| d.deadline.saturating_sub(now).clamp(1, i64::from(i32::MAX)) as i32)
                .min()
                .unwrap_or(-1)
        });
    }
    fn replace(&mut self, rows: &[Entry], target: i32, now: i64, timers: &mut Timers) {
        self.queue.clear();
        if !self.enabled || self.remote {
            return;
        }
        let target = target.max(1);
        for entry in rows {
            if self.can_queue(entry, target, now) {
                self.queue.push_back(Intent {
                    path: entry.path.clone(),
                    target,
                });
            }
        }
        if !self.queue.is_empty() {
            self.schedule(timers, 50);
        }
    }
    pub fn visible(
        &mut self,
        first: i32,
        last: i32,
        target: i32,
        rows: &[Entry],
        now: i64,
    ) -> Timers {
        self.visible =
            (self.enabled && !self.remote && last >= first).then_some((first, last, target.max(1)));
        let mut timers = Timers::default();
        self.replace(
            if last >= first { rows } else { &[] },
            target,
            now,
            &mut timers,
        );
        self.arm(&mut timers, now);
        timers
    }
    pub fn select(&mut self, path: &str, target: i32, entry: Option<&Entry>, now: i64) -> Timers {
        let mut timers = Timers::default();
        if self.remote {
            return timers;
        }
        self.selected_path = path.to_owned();
        if path.is_empty() {
            self.selected = None;
            return timers;
        }
        let target = target.max(1);
        if !entry.is_some_and(|e| e.path == path && self.can_queue(e, target, now)) {
            return timers;
        }
        self.merge_selected(Intent {
            path: path.to_owned(),
            target,
        });
        self.schedule(&mut timers, 0);
        timers
    }
    fn merge_selected(&mut self, intent: Intent) {
        match &mut self.selected {
            Some(old) if old.path == intent.path => old.target = old.target.max(intent.target),
            _ => self.selected = Some(intent),
        }
    }
    pub fn retry(&mut self, rows: &[Entry], selected: Option<&Entry>, now: i64) -> Timers {
        let mut timers = Timers::default();
        if self.remote {
            return timers;
        }
        if self
            .deferred
            .values()
            .any(|d| (self.enabled || d.selected) && d.deadline <= now)
        {
            if self.enabled
                && let Some((_, _, target)) = self.visible
            {
                self.replace(rows, target, now, &mut timers);
            }
            let deferred = self
                .deferred
                .get(&self.selected_path)
                .filter(|d| d.selected && d.deadline <= now)
                .cloned();
            if let (Some(d), Some(e)) = (deferred, selected)
                && e.path == self.selected_path
                && e.version() == d.version
                && self.can_queue(e, d.intent.target, now)
            {
                self.merge_selected(d.intent);
            }
            self.schedule(&mut timers, 0);
        }
        self.arm(&mut timers, now);
        timers
    }
    pub fn dispatch(&mut self, rows: &[Entry], now: i64) -> Option<Batch> {
        if (!self.enabled && self.selected.is_none()) || self.remote || !self.in_flight.is_empty() {
            return None;
        }
        let selected = self.selected.is_some();
        let intents = if let Some(intent) = self.selected.take() {
            vec![intent]
        } else {
            let by_path: HashMap<_, _> = rows.iter().map(|e| (e.path.as_str(), e)).collect();
            while let Some(front) = self.queue.front() {
                let target = front.target;
                let entry = by_path.get(front.path.as_str());
                if entry.is_some_and(|e| self.can_queue(e, target, now)) {
                    break;
                }
                self.queue.pop_front();
            }
            let target = self.queue.front()?.target;
            let mut bytes = target.to_string().len() + 1;
            let mut intents = Vec::new();
            while let Some(intent) = self.queue.front() {
                let added = intent.path.len() + 1;
                if intents.len() == 32
                    || intent.target != target
                    || (!intents.is_empty() && bytes.saturating_add(added) > 262_144)
                {
                    break;
                }
                bytes = bytes.saturating_add(added);
                if let Some(intent) = self.queue.pop_front() {
                    intents.push(intent);
                }
            }
            intents
        };
        let target = intents.first()?.target;
        self.next_ticket = self.next_ticket.wrapping_add(1);
        let batch = Batch {
            ticket: self.next_ticket,
            generation: self.generation,
            epoch: self.epoch,
            target,
            intents,
            selected,
        };
        // Reserve before calling the backend, including during reentrant Qt signals.
        self.in_flight.insert(batch.ticket, batch.clone());
        Some(batch)
    }
    pub fn bind_request(&mut self, request_id: u64, ticket: u64) {
        if self.in_flight.contains_key(&ticket) {
            self.request_tickets.insert(request_id, ticket);
        }
    }
    pub fn take_request(&mut self, request_id: u64) -> Option<Batch> {
        let ticket = self.request_tickets.remove(&request_id)?;
        self.take(ticket)
    }
    fn take(&mut self, ticket: u64) -> Option<Batch> {
        self.in_flight.remove(&ticket)
    }
    pub fn resume(&self) -> Timers {
        let mut timers = Timers::default();
        self.schedule(&mut timers, 0);
        timers
    }
    fn accepts(&self, batch: &Batch) -> bool {
        batch.epoch == self.epoch
            && batch.generation == self.generation
            && !self.remote
            && (self.enabled || batch.selected)
    }
    pub fn item(
        &mut self,
        batch: &Batch,
        item: Item<'_>,
        entry: Option<&Entry>,
        now: i64,
    ) -> (Timers, Option<Update>) {
        let mut timers = Timers::default();
        let Some(entry) = entry else {
            return (timers, None);
        };
        let Some(intent) = batch.intents.iter().find(|i| i.path == item.path) else {
            return (timers, None);
        };
        if !self.accepts(batch)
            || item.path.is_empty()
            || entry.path != item.path
            || entry.version() != item.version
        {
            return (timers, None);
        }
        match item.status {
            "deferred" if item.retryable => {
                self.deferred.insert(
                    item.path.to_owned(),
                    Deferred {
                        version: entry.version(),
                        deadline: now.saturating_add(i64::from(item.retry_after.max(1))),
                        intent: intent.clone(),
                        selected: batch.selected,
                    },
                );
                self.arm(&mut timers, now);
            }
            "deferred" | "unavailable" | "unsupported" | "failed" => {
                self.deferred.remove(item.path);
                self.blocked.insert(item.path.to_owned(), entry.version());
                if matches!(item.status, "unsupported" | "failed") {
                    self.arm(&mut timers, now);
                }
            }
            "ready" | "generated" | "cached" | "direct" if item.local_valid => {
                return (
                    timers,
                    Some(Update {
                        generation: batch.generation,
                        epoch: batch.epoch,
                        selected: batch.selected,
                        entry: entry.clone(),
                        url: item.url.to_owned(),
                        target: tier_pixels(item.tier, batch.target),
                    }),
                );
            }
            _ => {}
        }
        (timers, None)
    }
    pub fn acknowledge(
        &mut self,
        update: &Update,
        entry: Option<&Entry>,
        success: bool,
        now: i64,
    ) -> Timers {
        let mut timers = Timers::default();
        // Model updates emit signals: a nested reset, disable or row replacement wins.
        if success
            && self.generation == update.generation
            && self.epoch == update.epoch
            && !self.remote
            && (self.enabled || update.selected)
            && entry.is_some_and(|e| {
                e.path == update.entry.path
                    && e.version() == update.entry.version()
                    && e.url == update.url
            })
        {
            let path = &update.entry.path;
            self.deferred.remove(path);
            self.blocked.remove(path);
            self.applied.insert(
                path.clone(),
                Applied {
                    version: update.entry.version(),
                    target: update.target,
                    url: update.url.clone(),
                },
            );
            self.arm(&mut timers, now);
        }
        timers
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn row(path: &str) -> Entry {
        Entry {
            path: path.to_owned(),
            ..Entry::default()
        }
    }
    #[test]
    fn blocked_results_are_scoped_to_source_version_and_ignore_unrequested_paths() {
        for status in ["failed", "unsupported", "unavailable", "deferred"] {
            let mut p = Preview::default();
            let mut rows = [row("a")];
            p.visible(0, 0, 128, &rows, 0);
            let b = p.dispatch(&rows, 0).unwrap();
            p.take(b.ticket);
            let item = Item {
                path: "a",
                version: "0:0",
                status,
                url: "",
                tier: "",
                local_valid: false,
                retryable: false,
                retry_after: 0,
            };
            p.item(&b, item, Some(&rows[0]), 0);
            p.visible(0, 0, 128, &rows, 0);
            assert!(!p.pending(), "{status}");
            rows[0].modified = 1;
            p.visible(0, 0, 128, &rows, 0);
            assert!(p.pending(), "{status}");
        }
        let mut p = Preview::default();
        let rows = [row("a")];
        p.visible(0, 0, 128, &rows, 0);
        let b = p.dispatch(&rows, 0).unwrap();
        p.take(b.ticket);
        let other = row("other");
        let item = Item {
            path: "other",
            version: "0:0",
            status: "failed",
            url: "",
            tier: "",
            local_valid: false,
            retryable: false,
            retry_after: 0,
        };
        p.item(&b, item, Some(&other), 0);
        p.visible(0, 0, 128, &[other], 0);
        assert!(p.pending());
    }
    #[test]
    fn only_current_url_and_version_acknowledgments_suppress_upgrades() {
        let mut p = Preview::default();
        let mut rows = [row("a")];
        p.visible(0, 0, 128, &rows, 0);
        let b = p.dispatch(&rows, 0).unwrap();
        p.take(b.ticket);
        let item = Item {
            path: "a",
            version: "0:0",
            status: "cached",
            url: "file:///cache/a",
            tier: "large",
            local_valid: true,
            retryable: false,
            retry_after: 0,
        };
        let (_, update) = p.item(&b, item, Some(&rows[0]), 0);
        let update = update.unwrap();
        rows[0].url = update.url.clone();
        rows[0].has_url = true;
        p.acknowledge(&update, Some(&rows[0]), true, 0);
        p.visible(0, 0, 256, &rows, 0);
        assert!(!p.pending());
        p.visible(0, 0, 512, &rows, 0);
        assert!(p.pending());
        rows[0].url.clear();
        rows[0].has_url = false;
        p.visible(0, 0, 128, &rows, 0);
        assert!(p.pending());
    }
    #[test]
    fn visible_range_clamps_to_model_and_preserves_empty_ranges() {
        assert_eq!(visible_range(-3, 2, 4), 0..3);
        assert_eq!(visible_range(2, i32::MAX, 4), 2..4);
        assert!(visible_range(4, 9, 4).is_empty());
        assert!(visible_range(2, 1, 4).is_empty());
        assert!(visible_range(-3, -1, 4).is_empty());
        assert!(visible_range(0, 9, 0).is_empty());
    }

    #[test]
    fn direct_image_extensions_are_case_insensitive_and_unknown_tiers_do_not_suppress() {
        assert!(direct_image("/写真.JpEg"));
        assert!(!direct_image("/movie.mp4"));
        let mut p = Preview::default();
        let mut entry = row("a");
        entry.has_url = true;
        entry.url = "file:///cache/a".to_owned();
        entry.tier = "direct".to_owned();
        p.visible(0, 0, 128, &[entry.clone()], 0);
        assert!(p.pending());
        entry.tier = "large".to_owned();
        p.visible(0, 0, 256, &[entry.clone()], 0);
        assert!(!p.pending());
        entry.limited = true;
        p.visible(0, 0, 512, &[entry], 0);
        assert!(!p.pending());
    }

    #[test]
    fn preview_kind_preserves_policy_precedence() {
        assert_eq!(preview_kind(false, false, false, false, "/photo.PNG"), 2);
        assert_eq!(preview_kind(false, false, false, true, "/photo.txt"), 1);
        assert_eq!(preview_kind(false, false, false, false, "/document.txt"), 0);
        assert_eq!(preview_kind(true, false, false, true, "/photo.png"), 0);
        assert_eq!(preview_kind(false, true, false, false, "/photo.png"), 0);
        assert_eq!(preview_kind(false, false, true, false, "/photo.png"), 0);
    }
    #[test]
    fn old_requests_block_transport_but_do_not_suppress_new_generation() {
        let mut p = Preview::default();
        let rows = [row("a")];
        p.visible(0, 0, 128, &rows, 0);
        let old = p.dispatch(&rows, 0).unwrap();
        p.begin(1, false);
        p.visible(0, 0, 128, &rows, 0);
        assert!(p.dispatch(&rows, 0).is_none());
        p.take(old.ticket);
        assert_eq!(p.dispatch(&rows, 0).unwrap().intents[0].path, "a");
    }
    #[test]
    fn selected_priority_survives_grid_disable_and_viewport_replacement() {
        let mut p = Preview::default();
        let rows = [row("grid")];
        let selected = row("selected");
        p.enable(false);
        p.select("selected", 512, Some(&selected), 0);
        p.visible(0, 0, 128, &rows, 0);
        let batch = p.dispatch(&[], 0).unwrap();
        assert!(batch.selected);
        assert_eq!(batch.target, 512);
    }
    #[test]
    fn batch_limits_use_utf8_bytes_and_allow_first_oversized_path() {
        let mut p = Preview::default();
        let rows: Vec<_> = (0..40).map(|i| row(&format!("写真{i}"))).collect();
        p.visible(0, 39, 128, &rows, 0);
        assert_eq!(p.dispatch(&rows, 0).unwrap().intents.len(), 32);
        let mut p = Preview::default();
        let rows = [row(&"é".repeat(140_000)), row("next")];
        p.visible(0, 1, 128, &rows, 0);
        let b = p.dispatch(&rows, 0).unwrap();
        assert_eq!(b.intents.len(), 1);
        p.take(b.ticket);
        assert_eq!(p.dispatch(&rows, 0).unwrap().intents[0].path, "next");
    }
    #[test]
    fn retries_use_deadlines_and_source_changes_escape_suppression() {
        let mut p = Preview::default();
        let mut rows = [row("a")];
        p.visible(0, 0, 128, &rows, 0);
        let b = p.dispatch(&rows, 0).unwrap();
        p.take(b.ticket);
        let item = Item {
            path: "a",
            version: "0:0",
            status: "deferred",
            url: "",
            tier: "",
            local_valid: false,
            retryable: true,
            retry_after: 100,
        };
        let (timers, _) = p.item(&b, item, Some(&rows[0]), 10);
        assert_eq!(timers.retry, Some(100));
        p.visible(0, 0, 128, &rows, 50);
        assert!(!p.pending());
        p.retry(&rows, None, 110);
        assert!(p.pending());
        rows[0].size = 1;
        p.visible(0, 0, 128, &rows, 60);
        assert!(p.pending());
    }
    #[test]
    fn reentrant_reset_rejects_acknowledgment_even_with_same_public_generation() {
        let mut p = Preview::default();
        let mut rows = [row("a")];
        p.visible(0, 0, 128, &rows, 0);
        let b = p.dispatch(&rows, 0).unwrap();
        p.take(b.ticket);
        let item = Item {
            path: "a",
            version: "0:0",
            status: "ready",
            url: "file:///cache/a",
            tier: "large",
            local_valid: true,
            retryable: false,
            retry_after: 0,
        };
        let (_, update) = p.item(&b, item, Some(&rows[0]), 0);
        p.begin(0, false);
        rows[0].url = "file:///cache/a".to_owned();
        p.acknowledge(&update.unwrap(), Some(&rows[0]), true, 0);
        p.visible(0, 0, 128, &rows, 0);
        assert!(p.pending());
    }
}
