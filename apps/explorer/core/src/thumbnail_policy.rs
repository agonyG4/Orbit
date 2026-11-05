//! Qt-independent thumbnail preparation policy rules.

use std::collections::{BTreeMap, BTreeSet};

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(i32)]
pub enum Mode {
    Automatic = 0,
    Always = 1,
    OnOpen = 2,
}

#[derive(Clone, Default)]
struct History {
    visits: BTreeSet<i64>,
    promoted: bool,
}

/// Policy state. Paths are lexical and use Qt-compatible clean-path semantics at the boundary.
#[derive(Clone, Default)]
pub struct ThumbnailPolicy {
    defaults: Vec<String>,
    modes: BTreeMap<String, Mode>,
    history: BTreeMap<String, History>,
}

fn date(s: &str) -> Option<i64> {
    let b = s.as_bytes();
    if b.len() != 10
        || !s.is_ascii()
        || !b.iter().enumerate().all(|(i, c)| {
            if i == 4 || i == 7 {
                *c == b'-'
            } else {
                c.is_ascii_digit()
            }
        })
    {
        return None;
    }
    let y = s[0..4].parse::<i32>().ok()?;
    let m = s[5..7].parse::<i32>().ok()?;
    let d = s[8..10].parse::<i32>().ok()?;
    if y < 1 {
        return None;
    }
    if !(1..=12).contains(&m) {
        return None;
    }
    let leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
    let md = [
        31,
        if leap { 29 } else { 28 },
        31,
        30,
        31,
        30,
        31,
        31,
        30,
        31,
        30,
        31,
    ];
    if d < 1 || d > md[(m - 1) as usize] {
        return None;
    }
    let yy = y - i32::from(m <= 2);
    let era = yy.div_euclid(400);
    let yoe = yy - era * 400;
    let mp = m + if m > 2 { -3 } else { 9 };
    Some(i64::from(
        era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + (153 * mp + 2) / 5 + d - 1,
    ))
}
fn valid_path(p: &str) -> bool {
    p.starts_with('/') && !p.is_empty() && !p.contains('\0')
}
fn normalize(p: &str) -> String {
    let mut parts: Vec<&str> = Vec::new();
    for part in p.split('/') {
        match part {
            "" | "." => {}
            ".." => {
                if parts.last().is_some_and(|part| *part != "..") {
                    parts.pop();
                } else {
                    parts.push("..");
                }
            }
            _ => parts.push(part),
        }
    }
    if parts.is_empty() {
        "/".into()
    } else {
        format!("/{}", parts.join("/"))
    }
}
fn utf16_cmp(a: &str, b: &str) -> std::cmp::Ordering {
    a.encode_utf16().cmp(b.encode_utf16())
}
fn ancestor(a: &str, p: &str) -> bool {
    a == p
        || (a == "/" && p.starts_with('/'))
        || p.strip_prefix(a).is_some_and(|r| r.starts_with('/'))
}
impl ThumbnailPolicy {
    pub fn new(defaults: Vec<String>, home: &str) -> Self {
        let mut p = Self::default();
        let home = normalize(home);
        p.defaults = defaults
            .into_iter()
            .filter(|s| valid_path(s))
            .map(|s| normalize(&s))
            .filter(|s| s != "/" && s != &home)
            .collect();
        p.defaults.sort_by(|a, b| utf16_cmp(a, b));
        p.defaults.dedup();
        p
    }
    #[cfg(test)]
    pub fn record_visit(&mut self, path: &str, day: &str) -> bool {
        self.record_visit_day(path, date(day))
    }

    pub fn record_visit_day(&mut self, path: &str, day: Option<i64>) -> bool {
        let (Some(day), true) = (day, valid_path(path)) else {
            return false;
        };
        let path = normalize(path);
        let row = if !self.history.contains_key(&path) && self.history.len() >= 512 {
            let is_protected = |candidate: &str| {
                self.defaults
                    .iter()
                    .any(|r| ancestor(r, candidate) || ancestor(candidate, r))
                    || self
                        .modes
                        .keys()
                        .any(|r| r == candidate || ancestor(r, candidate))
            };
            let oldest = |skip_protected: bool| {
                self.history
                    .iter()
                    .filter(|(r, _)| !skip_protected || !is_protected(r))
                    .min_by(|(ap, ah), (bp, bh)| {
                        let al = ah.visits.last().copied();
                        let bl = bh.visits.last().copied();
                        al.cmp(&bl).then_with(|| utf16_cmp(ap, bp))
                    })
                    .map(|(k, _)| k.clone())
            };
            let Some(victim) = oldest(true).or_else(|| oldest(false)) else {
                return false;
            };
            self.history.remove(&victim);
            self.history.entry(path.clone()).or_default()
        } else {
            self.history.entry(path.clone()).or_default()
        };
        if row.visits.contains(&day) {
            return true;
        }
        row.visits.retain(|v| *v <= day + 27);
        let newest = row.visits.iter().copied().max().unwrap_or(day).max(day);
        if day < newest - 27 {
            return true;
        }
        row.visits.insert(day);
        row.visits.retain(|v| *v >= newest - 27);
        true
    }
    pub fn set_mode(&mut self, path: &str, mode: Mode) -> bool {
        if !valid_path(path) {
            return false;
        }
        let path = normalize(path);
        if mode == Mode::Automatic {
            self.modes.remove(&path);
        } else if self.modes.contains_key(&path) || self.modes.len() < 512 {
            self.modes.insert(path, mode);
        } else {
            return false;
        }
        true
    }
    pub fn mode(&self, path: &str) -> Mode {
        if !valid_path(path) {
            return Mode::Automatic;
        }
        let path = normalize(path);
        self.modes
            .iter()
            .filter(|(root, _)| ancestor(root, &path))
            .max_by_key(|(root, _)| root.encode_utf16().count())
            .map_or(Mode::Automatic, |(_, m)| *m)
    }
    fn score(h: &History, today: i64) -> f64 {
        h.visits
            .iter()
            .filter(|v| **v <= today && **v >= today - 27)
            .map(|v| 2f64.powf(-(today - *v) as f64 / 7.))
            .sum()
    }
    #[cfg(test)]
    pub fn prepared_roots(&mut self, today: &str) -> Vec<String> {
        self.prepared_roots_day(date(today))
    }

    pub fn prepared_roots_day(&mut self, today: Option<i64>) -> Vec<String> {
        if let Some(today) = today {
            for h in self.history.values_mut() {
                let n = h
                    .visits
                    .iter()
                    .filter(|v| **v >= today - 27 && **v <= today)
                    .count();
                let s = Self::score(h, today);
                if !h.promoted && n >= 3 && s >= 2.5 {
                    h.promoted = true
                } else if h.promoted && s < 0.75 {
                    h.promoted = false
                }
            }
        }
        let mut out = Vec::new();
        for r in &self.defaults {
            if self.mode(r) != Mode::OnOpen {
                out.push(r.clone())
            }
        }
        let mut ordered_modes: Vec<_> = self.modes.iter().collect();
        ordered_modes.sort_by(|(a, _), (b, _)| utf16_cmp(a, b));
        for (r, m) in ordered_modes {
            if *m == Mode::Always && !out.contains(r) {
                out.push(r.clone())
            }
        }
        let mut learned: Vec<_> = self
            .history
            .iter()
            .filter(|(r, h)| h.promoted && !out.contains(r) && self.mode(r) != Mode::OnOpen)
            .map(|(r, h)| (r.clone(), today.map_or(0.0, |t| Self::score(h, t))))
            .collect();
        learned.sort_by(|a, b| b.1.total_cmp(&a.1).then_with(|| utf16_cmp(&a.0, &b.0)));
        for (r, _) in learned.into_iter().take(16) {
            out.push(r)
        }
        out
    }
    #[cfg(test)]
    pub fn should_prepare(&mut self, path: &str, today: &str) -> bool {
        self.should_prepare_day(path, date(today))
    }

    pub fn should_prepare_day(&mut self, path: &str, today: Option<i64>) -> bool {
        if !valid_path(path) {
            return false;
        }
        let roots = self.prepared_roots_day(today);
        let path = normalize(path);
        match self.mode(&path) {
            Mode::Always => return true,
            Mode::OnOpen => return false,
            _ => (),
        }
        if self.defaults.iter().any(|r| ancestor(r, &path)) {
            return true;
        }
        roots.iter().any(|r| ancestor(r, &path))
    }

    pub fn load_json(&mut self, text: &str) -> bool {
        // QJsonDocument accepts a UTF-8 BOM at the beginning of persisted files.
        let text = text.strip_prefix('\u{feff}').unwrap_or(text);
        let Ok(root) = serde_json::from_str::<serde_json::Value>(text) else {
            return false;
        };
        if root.get("version").and_then(|v| v.as_f64()) != Some(1.0) {
            return false;
        }
        let (Some(modes), Some(history)) = (
            root.get("modes").and_then(|v| v.as_array()),
            root.get("history").and_then(|v| v.as_array()),
        ) else {
            return false;
        };
        let mut next = Self {
            defaults: self.defaults.clone(),
            ..Self::default()
        };
        for row in modes {
            let (Some(p), Some(m)) = (
                row.get("path").and_then(|v| v.as_str()),
                row.get("mode").and_then(|v| v.as_str()),
            ) else {
                continue;
            };
            if !valid_path(p) || next.modes.contains_key(&normalize(p)) {
                continue;
            }
            let mode = match m {
                "always" => Mode::Always,
                "on-open" => Mode::OnOpen,
                _ => continue,
            };
            if next.modes.len() >= 512 {
                break;
            }
            next.modes.insert(normalize(p), mode);
        }
        for row in history {
            let (Some(p), Some(vs), Some(promoted)) = (
                row.get("path").and_then(|v| v.as_str()),
                row.get("visits").and_then(|v| v.as_array()),
                row.get("promoted").and_then(|v| v.as_bool()),
            ) else {
                continue;
            };
            if !valid_path(p) || next.history.contains_key(&normalize(p)) {
                continue;
            }
            let mut h = History {
                promoted,
                ..History::default()
            };
            for v in vs {
                if let Some(d) = v.as_str().and_then(date) {
                    h.visits.insert(d);
                }
            }
            while h.visits.len() > 28 {
                if let Some(first) = h.visits.first().copied() {
                    h.visits.remove(&first);
                }
            }
            if !h.visits.is_empty() {
                if next.history.len() >= 512 {
                    break;
                }
                next.history.insert(normalize(p), h);
            }
        }
        self.modes = next.modes;
        self.history = next.history;
        true
    }
    pub fn save_json(&self) -> String {
        let mut ordered_modes: Vec<_> = self.modes.iter().collect();
        ordered_modes.sort_by(|(a, _), (b, _)| utf16_cmp(a, b));
        let mut ordered_history: Vec<_> = self.history.iter().collect();
        ordered_history.sort_by(|(a, _), (b, _)| utf16_cmp(a, b));
        let modes: Vec<_> = ordered_modes
            .into_iter()
            .map(|(path, mode)| {
                let name = match mode {
                    Mode::Always => "always",
                    Mode::OnOpen => "on-open",
                    Mode::Automatic => "automatic",
                };
                serde_json::json!({"path": path, "mode": name})
            })
            .collect();
        let history: Vec<_> = ordered_history
            .into_iter()
            .map(|(path, record)| {
                // QDate::toString(ISODate) returns an empty string outside years 1..9999.
                let visits: Vec<_> = record
                    .visits
                    .iter()
                    .map(|day| format_date(*day).unwrap_or_default())
                    .collect();
                serde_json::json!({"path": path, "visits": visits, "promoted": record.promoted})
            })
            .collect();
        serde_json::json!({"version": 1, "modes": modes, "history": history}).to_string()
    }
}
fn format_date(days: i64) -> Option<String> {
    // Inverse of the proleptic Gregorian conversion in date().
    let z = days;
    let era = z.div_euclid(146097);
    let doe = z - era * 146097;
    let yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    let mut y = yoe + era * 400;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = doy - (153 * mp + 2) / 5 + 1;
    let m = mp + if mp < 10 { 3 } else { -9 };
    y += i64::from(m <= 2);
    if !(1..=9999).contains(&y) {
        return None;
    }
    Some(format!("{y:04}-{m:02}-{d:02}"))
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn visit_promotion_and_decay() {
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        for d in ["2026-11-02", "2026-11-01", "2026-10-31"] {
            assert!(p.record_visit("/archive", d));
        }
        assert_eq!(p.prepared_roots("2026-11-02"), ["/archive"]);
        assert!(p.prepared_roots("2026-11-14").contains(&"/archive".into()));
        assert!(!p.prepared_roots("2026-11-16").contains(&"/archive".into()));
    }
    #[test]
    fn modes_respect_directory_boundaries() {
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        p.set_mode("/media", Mode::Always);
        p.set_mode("/media/private", Mode::OnOpen);
        assert!(!p.should_prepare("/media/private/file", "2026-11-02"));
        assert!(!p.should_prepare("/media2/file", "2026-11-02"));
    }
    #[test]
    fn invalid_values_rejected() {
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        assert!(!p.record_visit("relative", "2026-11-02"));
        assert!(!p.record_visit("/x", "2026-02-30"));
    }
    #[test]
    fn json_roundtrip_preserves_iso_dates() {
        let mut original = ThumbnailPolicy::new(vec![], "/home/test");
        assert!(original.record_visit("/roundtrip", "2026-11-02"));
        let json = original.save_json();
        assert!(json.contains("2026-11-02"), "{json}");
        let mut restored = ThumbnailPolicy::new(vec![], "/home/test");
        assert!(restored.load_json(&json));
        assert_eq!(restored.save_json(), json);
    }
    #[test]
    fn malformed_json_preserves_existing_state() {
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        p.set_mode("/keep", Mode::Always);
        let before = p.save_json();
        assert!(!p.load_json("{"));
        assert_eq!(p.save_json(), before);
    }
    #[test]
    fn version_one_accepts_integral_float_and_skips_invalid_rows_before_cap() {
        let mut rows = vec![serde_json::json!({"path":"relative","mode":"always"}); 600];
        rows.push(serde_json::json!({"path":"/accepted","mode":"always"}));
        let json = serde_json::json!({"version":1.0,"modes":rows,"history":[]}).to_string();
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        assert!(p.load_json(&json));
        assert_eq!(p.mode("/accepted"), Mode::Always);
    }
    #[test]
    fn defaults_are_cleaned_sorted_and_exclude_root_and_home() {
        let p = ThumbnailPolicy::new(
            vec![
                "/docs/".into(),
                "/docs".into(),
                "/".into(),
                "/home/test/".into(),
            ],
            "/home/test",
        );
        assert_eq!(p.defaults, ["/docs"]);
    }
    #[test]
    fn invalid_unicode_dates_are_rejected_without_panicking() {
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        assert!(!p.record_visit("/path", "2026-11-💥"));
    }
    #[test]
    fn visit_history_cap_evicts_oldest_unprotected_then_protected() {
        let mut p = ThumbnailPolicy::new(vec!["/docs".into()], "/home/test");
        for i in 0..512 {
            let path = format!("/docs/{i:03}");
            assert!(p.record_visit(&path, "2026-11-02"));
        }
        assert!(p.record_visit("/outside", "2026-11-02"));
        let json = p.save_json();
        assert!(json.contains("/outside"));
        assert_eq!(p.history.len(), 512);
    }
    #[test]
    fn mode_paths_and_queries_are_normalized() {
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        assert!(p.set_mode("/media/./photos/../", Mode::Always));
        assert_eq!(p.mode("/media/child"), Mode::Always);
    }
    #[test]
    fn should_prepare_evaluates_promotion_even_for_default_covered_path() {
        let mut p = ThumbnailPolicy::new(vec!["/docs".into()], "/home/test");
        for d in ["2026-11-02", "2026-11-01", "2026-10-31"] {
            p.record_visit("/learned", d);
        }
        assert!(p.should_prepare("/docs/a", "2026-11-02"));
        assert!(p.history["/learned"].promoted);
    }
    #[test]
    fn future_history_does_not_block_clock_recovery_visits() {
        let mut p = ThumbnailPolicy::new(vec![], "/home/test");
        let json = r#"{"version":1,"modes":[],"history":[{"path":"/future","visits":["2030-01-01"],"promoted":false}]}"#;
        assert!(p.load_json(json));
        for d in ["2026-10-31", "2026-11-01", "2026-11-02"] {
            assert!(p.record_visit("/future", d));
        }
        assert!(p.should_prepare("/future/photo.png", "2026-11-02"));
    }
}
