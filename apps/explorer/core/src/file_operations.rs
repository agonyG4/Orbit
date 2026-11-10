//! File transfer and clipboard policy; platform I/O is requested through effects.
use crate::mime_apps::clean_path;
use std::collections::HashSet;
use std::rc::Rc;
#[derive(Clone, Default)]
pub struct Item {
    pub source: String,
    pub target: String,
    pub status: String,
    pub code: String,
    pub error: String,
}
#[derive(Clone, Default)]
pub struct ResultData {
    pub id: u64,
    pub ok: bool,
    pub mode: String,
    pub destination: String,
    pub done: i32,
    pub total: i32,
    pub percent: i32,
    pub code: String,
    pub error: String,
    pub state: String,
    pub items: Rc<Vec<Item>>,
}
#[derive(Clone, Default)]
pub struct Request {
    pub sources: Rc<Vec<String>>,
    pub destination: String,
    pub mode: String,
    pub policy: String,
    pub rename: String,
}
#[derive(Clone)]
pub struct Probe {
    pub name: String,
    pub exists: bool,
}
fn probe_filesystem(request: &Request) -> Vec<Probe> {
    let directory = std::path::Path::new(&request.destination);
    let exists = directory.is_dir();
    request
        .sources
        .iter()
        .map(|source| {
            let name = source.rsplit('/').next().unwrap_or_default();
            Probe {
                name: name.to_owned(),
                exists: exists && directory.join(name).exists(),
            }
        })
        .collect()
}
#[derive(Clone, Copy, PartialEq, Eq)]
enum Phase {
    Idle,
    Reading,
    Probing,
    Conflict,
    Starting,
    Running,
}
pub enum Action {
    Read,
    Selection(Vec<String>),
    Copy,
    Cut,
    Paste {
        destination: String,
        policy: String,
    },
    Transfer {
        sources: Vec<String>,
        destination: String,
        mode: String,
        policy: String,
    },
    ClipboardRead {
        epoch: u64,
        files: Vec<String>,
    },
    Probed {
        epoch: u64,
        rows: Vec<Probe>,
    },
    ProbeFilesystem {
        epoch: u64,
    },
    Bound {
        epoch: u64,
        id: u64,
    },
    Cancel,
    Rename(String),
    Resolve(String),
    CancelConflict,
    Progress {
        id: u64,
        done: i32,
        total: i32,
        percent: i32,
        name: String,
    },
    Finished {
        id: u64,
        result: ResultData,
    },
    Failed {
        id: u64,
        message: String,
    },
}
#[derive(Clone)]
pub enum Effect {
    ClipboardChanged,
    SyncClipboard,
    StateChanged,
    ConflictChanged,
    ReadClipboard(Request),
    Probe(Request),
    Start(Request),
    Cancel(u64),
    Image(String),
    Finished(ResultData),
}
#[derive(Default)]
pub struct Output {
    pub effects: Vec<Effect>,
    pub accepted: bool,
}
#[derive(Clone)]
pub struct State {
    pub epoch: u64,
    pub clipboard_revision: u64,
    selection: Rc<Vec<String>>,
    pub clipboard: Rc<Vec<String>>,
    pub clipboard_mode: String,
    pub running: bool,
    pub progress: f64,
    pub percent: i32,
    pub filename: String,
    pub status: String,
    pub error: String,
    pub destination: String,
    pub done: i32,
    pub total: i32,
    pub mode: String,
    pub operation_state: String,
    pub items: Rc<Vec<Item>>,
    pub request: u64,
    pub conflict_visible: bool,
    pub conflicts: Rc<Vec<String>>,
    pub rename: String,
    phase: Phase,
    pending: Option<Request>,
    paste: bool,
    job_clipboard_revision: Option<u64>,
    has_clipboard: bool,
}
impl State {
    pub fn new(has_clipboard: bool) -> Self {
        Self {
            epoch: 0,
            clipboard_revision: 0,
            selection: Rc::default(),
            clipboard: Rc::default(),
            clipboard_mode: "copy".into(),
            running: false,
            progress: 0.,
            percent: 0,
            filename: String::new(),
            status: String::new(),
            error: String::new(),
            destination: String::new(),
            done: 0,
            total: 0,
            mode: String::new(),
            operation_state: String::new(),
            items: Rc::default(),
            request: 0,
            conflict_visible: false,
            conflicts: Rc::default(),
            rename: String::new(),
            phase: Phase::Idle,
            pending: None,
            paste: false,
            job_clipboard_revision: None,
            has_clipboard,
        }
    }
    fn busy(&self) -> bool {
        matches!(
            self.phase,
            Phase::Reading | Phase::Probing | Phase::Starting | Phase::Running
        )
    }
    pub fn cut_query(&self, path: &str, by_name: bool) -> bool {
        self.clipboard_mode == "cut"
            && self.clipboard.iter().any(|p| {
                if by_name {
                    p.rsplit('/').next().unwrap_or_default() == path
                } else {
                    clean_path(p) == clean_path(path)
                }
            })
    }
    fn clipboard_changed(&mut self, out: &mut Output, sync: bool) {
        self.clipboard_revision = self.clipboard_revision.wrapping_add(1);
        if sync {
            out.effects.push(Effect::SyncClipboard);
        }
        out.effects.push(Effect::ClipboardChanged);
    }
    fn begin(&mut self, request: Request, paste: bool, out: &mut Output) {
        self.epoch = self.epoch.wrapping_add(1);
        self.phase = Phase::Probing;
        self.paste = paste;
        self.job_clipboard_revision = (request.mode == "move" && self.clipboard_mode == "cut")
            .then_some(self.clipboard_revision);
        self.pending = Some(request.clone());
        out.effects.push(Effect::Probe(request));
        out.accepted = true;
    }
    fn start(&mut self, out: &mut Output) {
        let Some(request) = self.pending.as_ref() else {
            return;
        };
        self.destination = request.destination.clone();
        self.mode = request.mode.clone();
        self.error.clear();
        self.status = if self.mode == "move" {
            "Moving"
        } else {
            "Copying"
        }
        .into();
        self.done = 0;
        self.total = request.sources.len().min(i32::MAX as usize) as i32;
        self.percent = 0;
        self.progress = 0.;
        self.operation_state = "running".into();
        self.items = Rc::default();
        if !self.paste {
            self.filename.clear();
        }
        self.running = true;
        self.request = 0;
        self.phase = Phase::Starting;
        if self.conflict_visible || !self.paste {
            out.effects.push(Effect::ConflictChanged);
        }
        self.conflict_visible = false;
        self.conflicts = Rc::default();
        self.rename.clear();
        out.effects.push(Effect::Start(request.clone()));
        out.accepted = true;
    }
    fn matches(&self, id: u64) -> bool {
        id != 0 && self.phase == Phase::Running && id == self.request
    }
    fn reconcile(&mut self, result: &ResultData, out: &mut Output) {
        if self.job_clipboard_revision != Some(self.clipboard_revision)
            || self.clipboard_mode != "cut"
            || self.mode != "move"
        {
            return;
        }
        let Some(request) = &self.pending else {
            return;
        };
        let requested: HashSet<_> = request.sources.iter().map(|p| clean_path(p)).collect();
        let moved: HashSet<_> = if result.items.is_empty() {
            if result.ok {
                requested.clone()
            } else {
                HashSet::new()
            }
        } else {
            result
                .items
                .iter()
                .filter(|i| i.status == "moved")
                .map(|i| clean_path(&i.source))
                .filter(|p| requested.contains(p))
                .collect()
        };
        let before = self.clipboard.len();
        Rc::make_mut(&mut self.clipboard).retain(|p| !moved.contains(&clean_path(p)));
        if before != self.clipboard.len() {
            if self.clipboard.is_empty() {
                self.clipboard_mode.clear();
            }
            self.clipboard_changed(out, true);
        }
    }
    pub fn apply(&mut self, action: Action) -> Output {
        let mut out = Output::default();
        match action {
            Action::Read => {}
            Action::Selection(paths) => {
                self.selection = Rc::new(paths);
                out.accepted = true;
            }
            Action::Copy | Action::Cut if !self.selection.is_empty() => {
                let cut = matches!(action, Action::Cut);
                let repeated = if cut && self.clipboard_mode == "cut" {
                    let mut a = self.selection.as_ref().clone();
                    let mut b = self.clipboard.as_ref().clone();
                    a.sort();
                    b.sort();
                    a == b
                } else {
                    false
                };
                if repeated {
                    self.clipboard = Rc::default();
                    self.clipboard_mode.clear();
                } else {
                    self.clipboard = self.selection.clone();
                    self.clipboard_mode = if cut { "cut" } else { "copy" }.into();
                }
                self.clipboard_changed(&mut out, true);
                out.accepted = true;
            }
            Action::Paste {
                destination,
                policy,
            } if !self.busy() => {
                if self.clipboard.is_empty() {
                    if self.has_clipboard {
                        self.epoch = self.epoch.wrapping_add(1);
                        self.phase = Phase::Reading;
                        self.paste = true;
                        self.job_clipboard_revision = Some(self.clipboard_revision);
                        let request = Request {
                            destination,
                            policy,
                            mode: "copy".into(),
                            ..Request::default()
                        };
                        self.pending = Some(request.clone());
                        out.effects.push(Effect::ReadClipboard(request));
                        out.accepted = true;
                    }
                } else {
                    self.begin(
                        Request {
                            sources: self.clipboard.clone(),
                            destination,
                            policy,
                            mode: if self.clipboard_mode == "cut" {
                                "move"
                            } else {
                                "copy"
                            }
                            .into(),
                            rename: self.rename.clone(),
                        },
                        true,
                        &mut out,
                    );
                }
            }
            Action::Transfer {
                sources,
                destination,
                mode,
                policy,
            } if !self.busy() && !sources.is_empty() && !destination.is_empty() => {
                self.begin(
                    Request {
                        sources: sources.into(),
                        destination,
                        policy,
                        mode: if mode == "move" { "move" } else { "copy" }.into(),
                        rename: String::new(),
                    },
                    false,
                    &mut out,
                );
            }
            Action::ClipboardRead { epoch, files }
                if epoch == self.epoch && self.phase == Phase::Reading =>
            {
                if self.job_clipboard_revision != Some(self.clipboard_revision) {
                    self.phase = Phase::Idle;
                    self.pending = None;
                    return out;
                }
                let Some(mut request) = self.pending.take() else {
                    return out;
                };
                out.accepted = true;
                if files.is_empty() {
                    self.phase = Phase::Idle;
                    out.effects.push(Effect::Image(request.destination));
                } else {
                    self.clipboard = Rc::new(files.clone());
                    self.clipboard_mode = "copy".into();
                    self.clipboard_changed(&mut out, false);
                    request.sources = Rc::new(files);
                    self.phase = Phase::Probing;
                    self.job_clipboard_revision = None;
                    self.pending = Some(request.clone());
                    out.effects.push(Effect::Probe(request));
                }
            }
            Action::ProbeFilesystem { epoch }
                if epoch == self.epoch && self.phase == Phase::Probing =>
            {
                let Some(request) = &self.pending else {
                    return out;
                };
                let rows = probe_filesystem(request);
                return self.apply(Action::Probed { epoch, rows });
            }
            Action::Probed { epoch, rows }
                if epoch == self.epoch && self.phase == Phase::Probing =>
            {
                let Some(request) = &self.pending else {
                    return out;
                };
                if rows.len() != request.sources.len() {
                    return out;
                }
                self.conflicts = rows
                    .iter()
                    .zip(request.sources.iter())
                    .filter(|(row, _)| !row.name.is_empty() && row.exists)
                    .map(|(_, source)| source.clone())
                    .collect::<Vec<_>>()
                    .into();
                out.accepted = true;
                if self.conflicts.is_empty() {
                    self.start(&mut out);
                } else {
                    self.conflict_visible = true;
                    self.rename.clear();
                    self.phase = Phase::Conflict;
                    out.effects.push(Effect::ConflictChanged);
                }
            }
            Action::Bound { epoch, id } if epoch == self.epoch && self.phase == Phase::Starting => {
                self.request = id;
                out.accepted = true;
                if id == 0 {
                    self.running = false;
                    self.phase = Phase::Idle;
                    self.pending = None;
                    self.operation_state = "failed".into();
                    self.status.clear();
                    self.error = "The file operation backend did not accept the request.".into();
                } else {
                    self.phase = Phase::Running;
                }
                out.effects.push(Effect::StateChanged);
            }
            Action::Cancel if self.matches(self.request) => {
                let id = self.request;
                self.request = 0;
                self.running = false;
                self.phase = Phase::Idle;
                self.pending = None;
                self.status = "Cancelled".into();
                self.error.clear();
                self.operation_state = "cancelled".into();
                out.effects.push(Effect::Cancel(id));
                out.effects.push(Effect::StateChanged);
                out.accepted = true;
            }
            Action::Rename(name) if name != self.rename => {
                self.rename = name;
                out.effects.push(Effect::ConflictChanged);
                out.accepted = true;
            }
            Action::Resolve(policy) if self.conflict_visible && self.phase == Phase::Conflict => {
                self.epoch = self.epoch.wrapping_add(1);
                if let Some(request) = &mut self.pending {
                    request.policy = policy;
                    request.rename = self.rename.clone();
                }
                self.conflict_visible = false;
                self.conflicts = Rc::default();
                out.effects.push(Effect::ConflictChanged);
                self.start(&mut out);
            }
            Action::CancelConflict if self.conflict_visible => {
                self.conflict_visible = false;
                self.conflicts = Rc::default();
                self.rename.clear();
                self.pending = None;
                self.phase = Phase::Idle;
                out.effects.push(Effect::ConflictChanged);
                out.accepted = true;
            }
            Action::Progress {
                id,
                done,
                total,
                percent,
                name,
            } if self.matches(id) => {
                self.done = done;
                self.total = total;
                self.percent = percent;
                self.progress = f64::from(percent) / 100.;
                self.filename = name;
                out.effects.push(Effect::StateChanged);
                out.accepted = true;
            }
            Action::Finished { id, result } if self.matches(id) => {
                self.done = result.done;
                self.total = result.total;
                self.percent = result.percent;
                self.progress = f64::from(result.percent) / 100.;
                self.error = result.error.clone();
                self.operation_state = if result.state.is_empty() {
                    if result.ok { "success" } else { "failed" }.into()
                } else {
                    result.state.clone()
                };
                self.items = result.items.clone();
                self.running = false;
                self.phase = Phase::Idle;
                self.reconcile(&result, &mut out);
                self.pending = None;
                out.effects.push(Effect::StateChanged);
                out.effects.push(Effect::Finished(result));
                out.accepted = true;
            }
            Action::Failed { id, message } if self.matches(id) => {
                self.error = message;
                self.status.clear();
                self.operation_state = "failed".into();
                self.items = Rc::default();
                self.running = false;
                self.phase = Phase::Idle;
                self.pending = None;
                out.effects.push(Effect::StateChanged);
                out.accepted = true;
            }
            _ => {}
        }
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn filesystem_probe_preserves_source_order_and_qt_filenames() {
        let directory = tempfile::tempdir().unwrap();
        std::fs::write(directory.path().join("exists.txt"), b"x").unwrap();
        #[cfg(unix)]
        std::os::unix::fs::symlink("missing", directory.path().join("dangling.txt")).unwrap();
        let sources = vec![
            "/source/exists.txt".into(),
            "/source/missing.txt".into(),
            "/source/dangling.txt".into(),
            "/source/".into(),
            ".".into(),
        ];
        let request = Request {
            sources: sources.into(),
            destination: directory.path().to_string_lossy().into_owned(),
            ..Request::default()
        };
        let probes = probe_filesystem(&request);
        assert_eq!(
            probes.iter().map(|p| p.name.as_str()).collect::<Vec<_>>(),
            ["exists.txt", "missing.txt", "dangling.txt", "", "."]
        );
        assert_eq!(
            probes.iter().map(|p| p.exists).collect::<Vec<_>>(),
            [true, false, false, true, true]
        );
        let missing = Request {
            destination: directory
                .path()
                .join("missing")
                .to_string_lossy()
                .into_owned(),
            ..request
        };
        assert!(probe_filesystem(&missing).iter().all(|p| !p.exists));
    }
    fn transfer() -> Action {
        Action::Transfer {
            sources: vec!["/a".into()],
            destination: "/out".into(),
            mode: "move".into(),
            policy: "keep-both".into(),
        }
    }
    fn probe(s: &mut State, conflicts: bool) {
        s.apply(Action::Probed {
            epoch: s.epoch,
            rows: vec![Probe {
                name: "a".into(),
                exists: conflicts,
            }],
        });
    }
    fn bind(s: &mut State, id: u64) {
        s.apply(Action::Bound { epoch: s.epoch, id });
    }
    #[test]
    fn repeated_cut_is_order_insensitive_and_empty_selection_is_a_noop() {
        let mut s = State::new(false);
        s.apply(Action::Selection(vec!["/b".into(), "/a".into()]));
        s.apply(Action::Cut);
        s.apply(Action::Selection(Vec::new()));
        assert!(s.apply(Action::Copy).effects.is_empty());
        s.apply(Action::Selection(vec!["/a".into(), "/b".into()]));
        s.apply(Action::Cut);
        assert!(s.clipboard.is_empty());
        assert!(s.clipboard_mode.is_empty());
    }
    #[test]
    fn cut_conflict_and_rename_retain_move_mode_and_the_chosen_name() {
        let mut s = State::new(false);
        s.apply(Action::Selection(vec!["/a".into()]));
        s.apply(Action::Cut);
        s.apply(Action::Paste {
            destination: "/out".into(),
            policy: "keep-both".into(),
        });
        probe(&mut s, true);
        assert!(s.conflict_visible);
        s.apply(Action::Rename("renamed".into()));
        let out = s.apply(Action::Resolve("rename".into()));
        assert!(
            matches!(out.effects.last(), Some(Effect::Start(r)) if r.mode == "move" && r.rename == "renamed")
        );
        assert!(s.rename.is_empty());
    }
    #[test]
    fn partial_move_only_removes_confirmed_job_sources_from_unchanged_cut_clipboard() {
        let mut s = State::new(false);
        s.apply(Action::Selection(vec!["/a".into(), "/b".into()]));
        s.apply(Action::Cut);
        s.apply(transfer());
        probe(&mut s, false);
        bind(&mut s, 5);
        let result = ResultData {
            ok: true,
            items: vec![
                Item {
                    source: "/a".into(),
                    status: "moved".into(),
                    ..Item::default()
                },
                Item {
                    source: "/b".into(),
                    status: "moved".into(),
                    ..Item::default()
                },
            ]
            .into(),
            ..ResultData::default()
        };
        s.apply(Action::Finished { id: 5, result });
        assert_eq!(s.clipboard.as_slice(), ["/b"]);
    }
    #[test]
    fn a_new_cut_and_cancelled_or_duplicate_replies_are_not_overwritten() {
        let mut s = State::new(false);
        s.apply(Action::Selection(vec!["/a".into()]));
        s.apply(Action::Cut);
        s.apply(transfer());
        probe(&mut s, false);
        bind(&mut s, 5);
        s.apply(Action::Selection(vec!["/new".into()]));
        s.apply(Action::Cut);
        s.apply(Action::Finished {
            id: 5,
            result: ResultData {
                ok: true,
                ..ResultData::default()
            },
        });
        assert_eq!(s.clipboard.as_slice(), ["/new"]);
        assert!(
            !s.apply(Action::Finished {
                id: 5,
                result: ResultData::default()
            })
            .accepted
        );
        s.apply(transfer());
        probe(&mut s, false);
        bind(&mut s, 6);
        s.apply(Action::Cancel);
        assert!(
            !s.apply(Action::Finished {
                id: 6,
                result: ResultData::default()
            })
            .accepted
        );
        assert_eq!(s.operation_state, "cancelled");
    }
    #[test]
    fn reservations_refusal_and_stale_preflights_do_not_strand_jobs() {
        let mut s = State::new(false);
        s.apply(transfer());
        assert!(!s.apply(transfer()).accepted);
        assert!(
            !s.apply(Action::Probed {
                epoch: s.epoch + 1,
                rows: Vec::new()
            })
            .accepted
        );
        probe(&mut s, false);
        bind(&mut s, 0);
        assert!(!s.running);
        assert_eq!(s.operation_state, "failed");
        assert!(s.apply(transfer()).accepted);
    }
}
