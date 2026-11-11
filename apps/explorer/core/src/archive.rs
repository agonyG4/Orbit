//! Archive workflow policy and Qt-compatible path/name projections.
use crate::mime_apps::join_path;
#[derive(Clone, Debug, Default)]
pub struct Capability {
    pub id: String,
    pub label: String,
    pub extension: String,
    pub extension_lower: String,
    pub create: bool,
    pub extract: bool,
    pub profiles: Vec<String>,
    pub create_provider: String,
    pub extract_provider: String,
    pub create_password: bool,
    pub extract_password: bool,
}
#[derive(Clone, Debug)]
pub struct Request {
    pub kind: String,
    pub sources: Vec<String>,
    pub path: String,
    pub destination: String,
    pub format: String,
    pub profile: String,
    pub password: String,
    pub policy: String,
    pub mode: String,
}
impl Default for Request {
    fn default() -> Self {
        Self {
            kind: String::new(),
            sources: Vec::new(),
            path: String::new(),
            destination: String::new(),
            format: String::new(),
            profile: String::new(),
            password: String::new(),
            policy: "keep-both".into(),
            mode: "new-directory".into(),
        }
    }
}
#[derive(Clone, Debug)]
pub struct Numbers {
    pub done: i32,
    pub total: i32,
    pub bytes_done: i64,
    pub bytes_total: i64,
    pub progress: f64,
    pub percent: i32,
}
impl Default for Numbers {
    fn default() -> Self {
        Self {
            done: 0,
            total: 0,
            bytes_done: -1,
            bytes_total: -1,
            progress: 0.,
            percent: 0,
        }
    }
}
#[derive(Clone, Debug, Default)]
pub struct ResultData {
    pub operation: String,
    pub state: String,
    pub error_code: String,
    pub error_message: String,
    pub destination: String,
    pub phase: String,
    pub numbers: Numbers,
    pub capabilities: Vec<Capability>,
}
#[derive(Clone, Debug, Default)]
pub struct Progress {
    pub operation: String,
    pub phase: String,
    pub numbers: Numbers,
    pub path: String,
    pub name: String,
    pub status: String,
}
#[derive(Clone, Copy, Debug)]
enum StartKind {
    Capabilities,
    Create,
    Extract,
    Continuation,
}
#[derive(Clone, Debug)]
pub struct Archive {
    pub request: u64,
    pub logical_request: u64,
    pub epoch: u64,
    pub workflow: Request,
    pending: Option<StartKind>,
    pub operation: String,
    pub workflow_state: String,
    pub path: String,
    pub destination: String,
    pub conflict_policy: String,
    pub running: bool,
    pub password_prompt: bool,
    pub conflict: bool,
    pub numbers: Numbers,
    pub phase: String,
    pub current_path: String,
    pub current_name: String,
    pub file_name: String,
    pub status: String,
    pub error: String,
    pub destination_result: String,
    pub password_error: String,
    pub conflict_destination: String,
    pub conflict_name: String,
    pub capabilities: Vec<Capability>,
    pub revision: i32,
}
impl Default for Archive {
    fn default() -> Self {
        Self {
            request: 0,
            logical_request: 0,
            epoch: 0,
            workflow: Request::default(),
            pending: None,
            operation: String::new(),
            workflow_state: "idle".into(),
            path: String::new(),
            destination: String::new(),
            conflict_policy: "keep-both".into(),
            running: false,
            password_prompt: false,
            conflict: false,
            numbers: Numbers::default(),
            phase: String::new(),
            current_path: String::new(),
            current_name: String::new(),
            file_name: String::new(),
            status: String::new(),
            error: String::new(),
            destination_result: String::new(),
            password_error: String::new(),
            conflict_destination: String::new(),
            conflict_name: String::new(),
            capabilities: Vec::new(),
            revision: 0,
        }
    }
}
pub enum Action {
    Read,
    Capabilities,
    Extract {
        path: String,
        lower_path: String,
        filename: String,
        lower_filename: String,
        destination: String,
        current: String,
        mode: i32,
    },
    Create {
        sources: Vec<String>,
        name: String,
        source_name: String,
        current: String,
        format: String,
        profile: String,
    },
    Password(String),
    Conflict(String),
    CancelPassword,
    CancelConflict,
    CancelActive,
    Bound {
        epoch: u64,
        id: u64,
    },
    Progress {
        id: u64,
        progress: Progress,
    },
    Finished {
        id: u64,
        result: ResultData,
        current: String,
        parent: String,
        conflict_name: String,
    },
    Failed {
        id: u64,
        code: String,
        message: String,
    },
}
#[derive(Clone, Debug)]
pub struct Completion {
    pub request: u64,
    pub operation: String,
    pub ok: bool,
    pub result: ResultData,
    pub waiting_cancel: bool,
}
#[derive(Clone, Debug)]
pub enum Effect {
    Publish,
    Capabilities,
    Start(Request),
    Cancel(u64),
    Selected(String),
    Finished(Completion),
}
#[derive(Default)]
pub struct Output {
    pub accepted: bool,
    pub effects: Vec<Effect>,
}
pub fn stem(name: &str, lower: &str) -> String {
    let suffixes = [
        ".tar.zst", ".tar.bz2", ".tar.xz", ".tar.gz", ".tzst", ".tbz2", ".txz", ".tgz", ".7z",
        ".zip", ".tar", ".rar",
    ];
    for suffix in suffixes {
        if lower.ends_with(suffix) {
            return name
                .chars()
                .take(name.chars().count().saturating_sub(suffix.len()))
                .collect();
        }
    }
    name.to_owned()
}

/// QFileInfo::fileName for the Unix path syntax used by the Explorer build.
/// Work on UTF-16 units so unpaired surrogates and embedded NULs survive the FFI.
pub fn qt_file_name(path: &[u16]) -> Vec<u16> {
    let end = path
        .iter()
        .rposition(|unit| *unit == b'/' as u16)
        .map_or(0, |i| i + 1);
    path[end..].to_vec()
}

/// QString::trimmed using QChar's whitespace categories for BMP code units.
pub fn qt_trimmed(value: &[u16]) -> Vec<u16> {
    fn is_space(unit: u16) -> bool {
        matches!(
            unit,
            0x0009
                ..=0x000d
                    | 0x0020
                    | 0x0085
                    | 0x00a0
                    | 0x1680
                    | 0x2028
                    | 0x2029
                    | 0x202f
                    | 0x205f
                    | 0x3000
        ) || (0x2000..=0x200a).contains(&unit)
    }
    let start = value
        .iter()
        .position(|unit| !is_space(*unit))
        .unwrap_or(value.len());
    let end = value
        .iter()
        .rposition(|unit| !is_space(*unit))
        .map_or(start, |i| i + 1);
    value[start..end].to_vec()
}

pub fn extension(format: &str) -> &'static str {
    match format {
        "7z" => ".7z",
        "tar" => ".tar",
        "tar.gz" | "tgz" => ".tar.gz",
        "tar.xz" | "txz" => ".tar.xz",
        "tar.zst" | "tzst" => ".tar.zst",
        _ => ".zip",
    }
}
impl Archive {
    pub fn occupied(&self) -> bool {
        self.running || self.password_prompt || self.conflict || self.pending.is_some()
    }
    pub fn can_extract(&self, lower: &str) -> bool {
        self.capabilities.iter().any(|c| {
            c.extract
                && (lower.ends_with(&format!(".{}", c.extension_lower))
                    || match c.id.as_str() {
                        "tar.gz" => lower.ends_with(".tgz"),
                        "tar.xz" => lower.ends_with(".txz"),
                        "tar.zst" => lower.ends_with(".tzst"),
                        "tar.bz2" => lower.ends_with(".tbz2") || lower.ends_with(".tar.bz2"),
                        _ => false,
                    })
        })
    }
    fn publish(&mut self, output: &mut Output) {
        self.revision = self.revision.wrapping_add(1);
        output.effects.push(Effect::Publish);
    }
    fn reserve(&mut self, request: Request, kind: StartKind, output: &mut Output) {
        self.conflict_policy = request.policy.clone();
        self.workflow = request.clone();
        self.pending = Some(kind);
        output.effects.push(Effect::Start(request));
        output.accepted = true;
    }
    fn reset(&mut self, operation: &str, filename: String) {
        self.epoch = self.epoch.wrapping_add(1);
        self.request = 0;
        self.logical_request = 0;
        self.operation = operation.into();
        self.file_name = filename;
        self.status = if operation == "create" {
            "Compressing..."
        } else {
            "Extracting..."
        }
        .into();
        self.error.clear();
        self.destination_result.clear();
        self.password_error.clear();
        self.password_prompt = false;
        self.conflict = false;
        self.conflict_destination.clear();
        self.conflict_name.clear();
        self.numbers = Numbers::default();
        self.phase.clear();
        self.current_path.clear();
        self.current_name.clear();
        self.running = true;
        self.workflow_state = "running".into();
    }
    fn continuation(&mut self, output: &mut Output) {
        self.password_error.clear();
        self.error.clear();
        self.destination_result.clear();
        self.numbers = Numbers::default();
        self.running = true;
        self.workflow_state = "running".into();
        self.password_prompt = false;
        self.status = "Extracting...".into();
        self.publish(output);
        self.reserve(self.workflow.clone(), StartKind::Continuation, output);
    }
    fn cancel_wait(&mut self, output: &mut Output) {
        let id = if self.logical_request != 0 {
            self.logical_request
        } else {
            self.request
        };
        self.password_prompt = false;
        self.conflict = false;
        self.workflow.password.clear();
        self.request = 0;
        self.logical_request = 0;
        self.workflow_state = "cancelled".into();
        self.status = "Cancelled".into();
        self.error.clear();
        self.publish(output);
        output.accepted = true;
        output.effects.push(Effect::Finished(Completion {
            request: id,
            operation: "extract".into(),
            ok: false,
            result: ResultData {
                state: "cancelled".into(),
                ..ResultData::default()
            },
            waiting_cancel: true,
        }));
    }
    fn finish(
        &mut self,
        id: u64,
        result: ResultData,
        current: &str,
        parent: &str,
        conflict_name: String,
        output: &mut Output,
    ) {
        if id == 0 || id != self.request {
            return;
        }
        output.accepted = true;
        let logical = if self.logical_request != 0 {
            self.logical_request
        } else {
            id
        };
        let operation = if result.operation.is_empty() {
            self.operation.clone()
        } else {
            result.operation.clone()
        };
        let success = result.state == "success";
        if operation == "capabilities" {
            self.capabilities = result.capabilities.clone();
            output.effects.push(Effect::Capabilities);
        }
        self.running = false;
        self.numbers = result.numbers.clone();
        self.phase = result.phase.clone();
        self.error = if success {
            String::new()
        } else {
            result.error_message.clone()
        };
        self.status = if success { "Completed" } else { "Failed" }.into();
        let mut selected = None;
        let waiting = match result.state.as_str() {
            "password-required" | "bad-password" => {
                self.workflow_state = "waiting-password".into();
                self.password_prompt = true;
                self.password_error = if result.state == "bad-password" {
                    "The password is incorrect."
                } else {
                    ""
                }
                .into();
                self.status = "Password required".into();
                true
            }
            "destination-conflict" => {
                self.conflict = true;
                self.conflict_destination = if result.destination.is_empty() {
                    self.destination.clone()
                } else {
                    result.destination.clone()
                };
                self.conflict_name = conflict_name;
                self.status = "Choose how to resolve the destination conflict".into();
                self.workflow_state = "waiting-conflict".into();
                true
            }
            "cancelled" => {
                self.workflow_state = "cancelled".into();
                self.error.clear();
                self.status = "Cancelled".into();
                false
            }
            "success" => {
                self.workflow_state = "success".into();
                self.destination_result = result.destination.clone();
                if matches!(operation.as_str(), "create" | "extract")
                    && !result.destination.is_empty()
                    && !current.is_empty()
                    && current == parent
                {
                    selected = Some(result.destination.clone());
                }
                false
            }
            _ => {
                self.workflow_state = "failed".into();
                false
            }
        };
        self.request = 0;
        // Complete cleanup before callbacks can reserve a new job.
        if !waiting && matches!(operation.as_str(), "create" | "extract") {
            self.workflow.password.clear();
            self.logical_request = 0;
        }
        self.publish(output);
        if let Some(path) = selected {
            output.effects.push(Effect::Selected(path));
        }
        if !waiting {
            output.effects.push(Effect::Finished(Completion {
                request: logical,
                operation,
                ok: success,
                result,
                waiting_cancel: false,
            }));
        }
    }
    pub fn apply(&mut self, action: Action) -> Output {
        let mut output = Output::default();
        match action {
            Action::Read => {}
            Action::Capabilities if !self.occupied() => {
                self.epoch = self.epoch.wrapping_add(1);
                self.reserve(
                    Request {
                        kind: "capabilities".into(),
                        ..Request::default()
                    },
                    StartKind::Capabilities,
                    &mut output,
                );
            }
            Action::Extract {
                path,
                lower_path,
                filename,
                lower_filename,
                destination,
                current,
                mode,
            } if !self.occupied() => {
                if path.is_empty()
                    || (!self.capabilities.is_empty() && !self.can_extract(&lower_path))
                {
                    return output;
                }
                let destination = if mode == 0 {
                    let name = if destination.is_empty() {
                        stem(&filename, &lower_filename)
                    } else {
                        destination
                    };
                    join_path(&current, &name)
                } else {
                    destination
                };
                if destination.is_empty() {
                    return output;
                }
                let request = Request {
                    kind: "extract".into(),
                    path: path.clone(),
                    destination: destination.clone(),
                    policy: if mode == 2 { "keep-both" } else { "prompt" }.into(),
                    mode: match mode {
                        1 => "into-directory",
                        2 => "auto",
                        _ => "new-directory",
                    }
                    .into(),
                    ..Request::default()
                };
                self.path = path;
                self.destination = destination;
                self.reset("extract", filename);
                self.publish(&mut output);
                self.reserve(request, StartKind::Extract, &mut output);
            }
            Action::Create {
                sources,
                name,
                source_name,
                current,
                format,
                profile,
            } if !self.occupied() => {
                if sources.is_empty() || format.is_empty() {
                    return output;
                }
                let name = if name.is_empty() {
                    if sources.len() == 1 {
                        source_name
                    } else {
                        "Archive".into()
                    }
                } else {
                    name
                };
                if matches!(name.as_str(), "." | "..") || name.contains(['/', '\\']) {
                    return output;
                }
                let request = Request {
                    kind: "create".into(),
                    sources: sources.clone(),
                    path: join_path(&current, &name),
                    format: format.clone(),
                    profile: if profile.is_empty() {
                        "balanced".into()
                    } else {
                        profile
                    },
                    ..Request::default()
                };
                self.path = sources[0].clone();
                self.destination = join_path(&current, &format!("{name}{}", extension(&format)));
                self.reset("create", name);
                self.publish(&mut output);
                self.reserve(request, StartKind::Create, &mut output);
            }
            Action::Password(password)
                if self.password_prompt && !self.running && !self.path.is_empty() =>
            {
                self.workflow.password = password;
                self.continuation(&mut output);
            }
            Action::Conflict(policy)
                if self.conflict
                    && !self.running
                    && matches!(policy.as_str(), "keep-both" | "overwrite") =>
            {
                self.conflict = false;
                self.conflict_policy = policy.clone();
                self.workflow.policy = policy;
                self.continuation(&mut output);
            }
            Action::CancelPassword if self.password_prompt => self.cancel_wait(&mut output),
            Action::CancelConflict if self.conflict => self.cancel_wait(&mut output),
            Action::CancelActive if self.running && self.request != 0 => {
                output.accepted = true;
                output.effects.push(Effect::Cancel(self.request));
            }
            Action::Bound { epoch, id } if epoch == self.epoch && self.pending.is_some() => {
                let Some(kind) = self.pending.take() else {
                    return output;
                };
                output.accepted = true;
                if id != 0 {
                    self.request = id;
                    if matches!(self.workflow.kind.as_str(), "create" | "extract")
                        && self.logical_request == 0
                    {
                        self.logical_request = id;
                    }
                    if matches!(kind, StartKind::Capabilities) {
                        self.operation = "capabilities".into();
                        self.running = true;
                        self.status = "Checking archive capabilities...".into();
                        self.publish(&mut output);
                    }
                } else {
                    match kind {
                        StartKind::Capabilities => {}
                        StartKind::Create => {
                            self.running = false;
                            self.workflow_state = "failed".into();
                            self.status = "Failed".into();
                            self.error = "The archive backend did not accept the request.".into();
                            self.publish(&mut output);
                        }
                        StartKind::Extract => {
                            self.running = false;
                            self.workflow_state = "failed".into();
                            self.publish(&mut output);
                        }
                        StartKind::Continuation => {
                            self.running = false;
                            self.password_prompt = true;
                            self.workflow_state = "waiting-password".into();
                            self.publish(&mut output);
                        }
                    }
                }
            }
            Action::Progress { id, progress } if id != 0 && id == self.request => {
                self.operation = progress.operation;
                self.phase = progress.phase;
                self.numbers = progress.numbers;
                self.current_path = progress.path;
                self.current_name = progress.name;
                if !progress.status.is_empty() {
                    self.status = progress.status;
                }
                self.publish(&mut output);
                output.accepted = true;
            }
            Action::Finished {
                id,
                result,
                current,
                parent,
                conflict_name,
            } => self.finish(id, result, &current, &parent, conflict_name, &mut output),
            Action::Failed { id, code, message } => {
                let result = ResultData {
                    operation: self.operation.clone(),
                    state: if code == "cancelled" {
                        "cancelled"
                    } else {
                        "provider-failed"
                    }
                    .into(),
                    error_code: code,
                    error_message: message,
                    ..ResultData::default()
                };
                self.finish(id, result, "", "", String::new(), &mut output);
            }
            _ => {}
        }
        output
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn qt_projections_preserve_utf16_units_and_path_boundaries() {
        let path = [b'/' as u16, b'a' as u16, 0xd800, b'/' as u16, b'b' as u16];
        assert_eq!(qt_file_name(&path), [b'b' as u16]);
        assert_eq!(qt_file_name(&[b'/' as u16]), Vec::<u16>::new());
    }
    #[test]
    fn qt_trimmed_uses_unicode_whitespace_and_keeps_nul() {
        let value = [0x00a0, b'a' as u16, 0, b'b' as u16, 0x3000];
        assert_eq!(qt_trimmed(&value), [b'a' as u16, 0, b'b' as u16]);
    }
    fn extract() -> Action {
        Action::Extract {
            path: "/tmp/a.zip".into(),
            lower_path: "/tmp/a.zip".into(),
            filename: "a.zip".into(),
            lower_filename: "a.zip".into(),
            destination: "/tmp/out".into(),
            current: String::new(),
            mode: 2,
        }
    }
    fn finish(id: u64, state: &str) -> Action {
        Action::Finished {
            id,
            result: ResultData {
                state: state.into(),
                operation: "extract".into(),
                ..ResultData::default()
            },
            current: String::new(),
            parent: String::new(),
            conflict_name: "out".into(),
        }
    }
    fn bind(a: &mut Archive, id: u64) {
        a.apply(Action::Bound { epoch: a.epoch, id });
    }
    #[test]
    fn continuations_keep_logical_identity_and_emit_one_terminal_completion() {
        let mut a = Archive::default();
        a.apply(extract());
        bind(&mut a, 10);
        assert!(
            !a.apply(finish(10, "password-required"))
                .effects
                .iter()
                .any(|e| matches!(e, Effect::Finished(_)))
        );
        a.apply(Action::Password("wrong".into()));
        bind(&mut a, 11);
        a.apply(finish(11, "bad-password"));
        assert_eq!(a.password_error, "The password is incorrect.");
        a.apply(Action::Password("right".into()));
        bind(&mut a, 12);
        a.apply(finish(12, "destination-conflict"));
        assert!(!a.apply(Action::Conflict("unsupported".into())).accepted);
        a.apply(Action::Conflict("overwrite".into()));
        assert_eq!(a.workflow.password, "right");
        bind(&mut a, 13);
        let output = a.apply(finish(13, "success"));
        assert!(
            matches!(&output.effects.last(), Some(Effect::Finished(c)) if c.request == 10 && c.ok)
        );
        assert!(a.workflow.password.is_empty());
        assert_eq!(a.logical_request, 0);
        assert!(!a.apply(finish(13, "success")).accepted);
    }
    #[test]
    fn stale_events_and_bindings_never_replace_new_work() {
        let mut a = Archive::default();
        a.apply(extract());
        let epoch = a.epoch;
        bind(&mut a, 10);
        assert!(!a.apply(finish(99, "success")).accepted);
        a.apply(finish(10, "success"));
        a.apply(extract());
        assert!(!a.apply(Action::Bound { epoch, id: 20 }).accepted);
        assert!(a.running);
        assert_eq!(a.request, 0);
        assert!(!a.apply(finish(0, "success")).accepted);
    }
    #[test]
    fn refusal_and_cancel_wait_preserve_workflow_contract() {
        let mut a = Archive::default();
        a.apply(extract());
        bind(&mut a, 0);
        assert_eq!(a.workflow_state, "failed");
        assert_eq!(a.status, "Extracting...");
        a.apply(extract());
        bind(&mut a, 10);
        a.apply(finish(10, "password-required"));
        a.apply(Action::Password("secret".into()));
        bind(&mut a, 0);
        assert!(a.password_prompt);
        assert_eq!(a.workflow_state, "waiting-password");
        let out = a.apply(Action::CancelPassword);
        assert!(
            matches!(out.effects.last(), Some(Effect::Finished(c)) if c.request == 10 && c.waiting_cancel)
        );
        assert_eq!(a.workflow_state, "cancelled");
        assert!(a.workflow.password.is_empty());
    }
    #[test]
    fn job_reservation_blocks_reentrant_starts_and_active_cancel_uses_transport_id() {
        let mut a = Archive::default();
        assert!(a.apply(extract()).accepted);
        assert!(!a.apply(extract()).accepted);
        bind(&mut a, 123);
        let out = a.apply(Action::CancelActive);
        assert!(matches!(out.effects[0], Effect::Cancel(123)));
        assert!(a.running);
    }
    #[test]
    fn names_formats_capabilities_and_publication_follow_existing_rules() {
        assert_eq!(stem("写真.TAR.ZST", "写真.tar.zst"), "写真");
        assert_eq!(extension("tgz"), ".tar.gz");
        assert_eq!(extension("unknown"), ".zip");
        let mut a = Archive::default();
        a.capabilities.push(Capability {
            id: "tar.zst".into(),
            extension_lower: "tar.zst".into(),
            extract: true,
            ..Capability::default()
        });
        assert!(a.can_extract("/tmp/a.tzst"));
        assert!(!a.can_extract("/tmp/a.zip"));
        let create = |name: &str| Action::Create {
            sources: vec!["/tmp/a".into()],
            name: name.into(),
            source_name: "a".into(),
            current: "/tmp/current".into(),
            format: "zip".into(),
            profile: String::new(),
        };
        assert!(!a.apply(create("../escape")).accepted);
        assert!(a.apply(create("bundle")).accepted);
        assert_eq!(a.destination, "/tmp/current/bundle.zip");
        bind(&mut a, 4);
        let out = a.apply(Action::Finished {
            id: 4,
            result: ResultData {
                operation: "create".into(),
                state: "success".into(),
                destination: "/tmp/current/bundle.zip".into(),
                ..ResultData::default()
            },
            current: "/tmp/current".into(),
            parent: "/tmp/current".into(),
            conflict_name: String::new(),
        });
        assert!(
            out.effects
                .iter()
                .any(|e| matches!(e, Effect::Selected(p) if p == "/tmp/current/bundle.zip"))
        );
    }
}
