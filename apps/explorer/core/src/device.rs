//! Device operation state and shared auto-mount ID policies.
use serde_json::Value;

fn sort_ids(ids: &mut Vec<String>) {
    ids.sort_by(|left, right| left.encode_utf16().cmp(right.encode_utf16()));
    ids.dedup();
}
fn parse_ids(json: &str) -> Vec<String> {
    let mut ids = match serde_json::from_str::<Value>(json.strip_prefix('\u{feff}').unwrap_or(json))
    {
        Ok(Value::Array(values)) => values
            .into_iter()
            .filter_map(|v| match v {
                Value::String(s) if !s.is_empty() => Some(s),
                _ => None,
            })
            .collect(),
        _ => Vec::new(),
    };
    sort_ids(&mut ids);
    ids
}
fn encode_ids(ids: &[String]) -> String {
    Value::Array(ids.iter().cloned().map(Value::String).collect()).to_string()
}
pub fn canonical_json(json: &str) -> String {
    encode_ids(&parse_ids(json))
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Refresh,
    Mount,
    MountAuto,
    Unmount,
    Remount,
}
impl Kind {
    fn label(self) -> &'static str {
        match self {
            Self::Refresh => "",
            Self::Mount => "mount",
            Self::MountAuto => "mount-auto",
            Self::Unmount => "unmount",
            Self::Remount => "remount",
        }
    }
}
#[derive(Clone, Copy)]
struct Active {
    kind: Kind,
    id: u64,
}
#[derive(Clone, Default)]
pub struct ResultData {
    pub ok: bool,
    pub mount: String,
    pub message: String,
}
pub enum Action {
    Read,
    Refresh,
    Start {
        kind: Kind,
        path: String,
        target: String,
        open: bool,
    },
    Bound {
        epoch: u64,
        id: u64,
    },
    DevicesReady(u64),
    OperationReady {
        id: u64,
        result: ResultData,
    },
    Failed {
        id: u64,
        message: String,
    },
    Toggle {
        id: String,
        enabled: bool,
    },
    Json(String),
}
#[derive(Clone)]
pub enum Effect {
    Error,
    Loading,
    Operation,
    AutoMount,
    Devices,
    Start(Kind, String),
    Finished(ResultData),
}
#[derive(Default)]
pub struct Output {
    pub accepted: bool,
    pub effects: Vec<Effect>,
}
#[derive(Clone)]
pub struct Device {
    pub epoch: u64,
    active: Option<Active>,
    pub loading: bool,
    pub error: String,
    pub operation_path: String,
    pub operation_type: String,
    pub operation_target: String,
    pub open: bool,
    pub last_mount: String,
    pub last_unmount: String,
    pub operation_error: String,
    ids: Vec<String>,
    pub json: String,
}
impl Device {
    pub fn new(json: &str) -> Self {
        let ids = parse_ids(json);
        let json = encode_ids(&ids);
        Self {
            epoch: 0,
            active: None,
            loading: false,
            error: String::new(),
            operation_path: String::new(),
            operation_type: String::new(),
            operation_target: String::new(),
            open: false,
            last_mount: String::new(),
            last_unmount: String::new(),
            operation_error: String::new(),
            ids,
            json,
        }
    }
    pub fn is_auto_mount(&self, id: &str) -> bool {
        self.ids.iter().any(|s| s == id)
    }
    pub fn request(&self) -> u64 {
        self.active.map_or(0, |a| a.id)
    }
    fn error(&mut self, message: String, out: &mut Output) {
        if message != self.error {
            self.error = message;
            out.effects.push(Effect::Error);
        }
    }
    fn loading(&mut self, value: bool, out: &mut Output) {
        if value != self.loading {
            self.loading = value;
            out.effects.push(Effect::Loading);
        }
    }
    fn clear_operation(&mut self, out: &mut Output) {
        self.operation_path.clear();
        self.operation_type.clear();
        self.operation_target.clear();
        self.open = false;
        out.effects.push(Effect::Operation);
    }
    fn matches(&self, id: u64) -> bool {
        id != 0 && self.active.is_some_and(|a| a.id == id)
    }
    fn failed(&mut self, message: String, out: &mut Output) {
        let Some(active) = self.active.take() else {
            return;
        };
        if active.kind == Kind::Refresh {
            self.loading(false, out);
            self.error(message, out);
        } else {
            self.operation_error = message.clone();
            self.clear_operation(out);
            out.effects.push(Effect::Finished(ResultData {
                message,
                ..ResultData::default()
            }));
        }
        out.accepted = true;
    }
    pub fn apply(&mut self, action: Action) -> Output {
        let mut out = Output::default();
        match action {
            Action::Read => {}
            Action::Refresh if self.active.is_none() => {
                self.epoch = self.epoch.wrapping_add(1);
                self.active = Some(Active {
                    kind: Kind::Refresh,
                    id: 0,
                });
                self.error(String::new(), &mut out);
                self.loading(true, &mut out);
                out.effects
                    .push(Effect::Start(Kind::Refresh, String::new()));
                out.accepted = true;
            }
            Action::Start {
                kind,
                path,
                target,
                open,
            } if self.active.is_none() && !path.is_empty() => {
                self.epoch = self.epoch.wrapping_add(1);
                self.active = Some(Active { kind, id: 0 });
                self.operation_path = path.clone();
                self.operation_type = kind.label().into();
                self.operation_target = target;
                self.open = open;
                self.operation_error.clear();
                out.effects.push(Effect::Operation);
                out.effects.push(Effect::Start(kind, path));
                out.accepted = true;
            }
            Action::Bound { epoch, id }
                if epoch == self.epoch && self.active.is_some_and(|a| a.id == 0) =>
            {
                if id == 0 {
                    self.failed(
                        "The device backend did not accept the request.".into(),
                        &mut out,
                    );
                } else if let Some(active) = &mut self.active {
                    active.id = id;
                    out.accepted = true;
                }
            }
            Action::DevicesReady(id)
                if self.matches(id) && self.active.is_some_and(|a| a.kind == Kind::Refresh) =>
            {
                self.active = None;
                self.error(String::new(), &mut out);
                self.loading(false, &mut out);
                out.effects.push(Effect::Devices);
                out.accepted = true;
            }
            Action::OperationReady { id, result }
                if self.matches(id) && self.active.is_some_and(|a| a.kind != Kind::Refresh) =>
            {
                let Some(active) = self.active.take() else {
                    return out;
                };
                self.operation_error = if result.ok {
                    String::new()
                } else {
                    result.message.clone()
                };
                if result.ok && !result.mount.is_empty() {
                    self.last_mount = result.mount.clone();
                }
                if result.ok && active.kind == Kind::Unmount {
                    self.last_unmount = self.operation_target.clone();
                }
                self.clear_operation(&mut out);
                out.effects.push(Effect::Finished(result));
                out.accepted = true;
            }
            Action::Failed { id, message } if self.matches(id) => self.failed(message, &mut out),
            Action::Toggle { id, enabled } if !id.is_empty() => {
                let present = self.is_auto_mount(&id);
                if present != enabled {
                    if enabled {
                        self.ids.push(id);
                        sort_ids(&mut self.ids);
                    } else {
                        self.ids.retain(|s| s != &id);
                    }
                    self.json = encode_ids(&self.ids);
                    out.effects.push(Effect::AutoMount);
                    out.accepted = true;
                }
            }
            Action::Json(json) => {
                let ids = parse_ids(&json);
                let json = encode_ids(&ids);
                if json != self.json {
                    self.ids = ids;
                    self.json = json;
                    out.effects.push(Effect::AutoMount);
                    out.accepted = true;
                }
            }
            _ => {}
        }
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    fn mount() -> Action {
        Action::Start {
            kind: Kind::Mount,
            path: "/dev/usb".into(),
            target: String::new(),
            open: true,
        }
    }
    fn bind(d: &mut Device, id: u64) {
        d.apply(Action::Bound { epoch: d.epoch, id });
    }
    #[test]
    fn json_policy_uses_utf16_order_and_filters_without_trimming_identifiers() {
        assert_eq!(
            canonical_json(r#"["\ue000","\ud800\udc00","usb",7,"",null,"usb"," usb "]"#),
            "[\" usb \",\"usb\",\"𐀀\",\"\u{e000}\"]"
        );
        assert_eq!(canonical_json("broken"), "[]");
        assert_eq!(canonical_json("{}"), "[]");
    }
    #[test]
    fn reservations_serialize_starts_and_reject_stale_bindings_and_zero_replies() {
        let mut d = Device::new("[]");
        d.apply(mount());
        let old = d.epoch;
        assert!(!d.apply(Action::Refresh).accepted);
        assert!(!d.apply(mount()).accepted);
        bind(&mut d, 10);
        assert!(
            !d.apply(Action::OperationReady {
                id: 0,
                result: ResultData::default()
            })
            .accepted
        );
        assert!(!d.apply(Action::DevicesReady(10)).accepted);
        d.apply(Action::OperationReady {
            id: 10,
            result: ResultData::default(),
        });
        d.apply(Action::Refresh);
        assert!(!d.apply(Action::Bound { epoch: old, id: 11 }).accepted);
        assert!(d.loading);
    }
    #[test]
    fn successful_operations_clear_transient_state_and_keep_mount_history() {
        let mut d = Device::new("[]");
        d.apply(mount());
        bind(&mut d, 5);
        let result = ResultData {
            ok: true,
            mount: "/media/USB".into(),
            message: "mounted".into(),
        };
        let out = d.apply(Action::OperationReady { id: 5, result });
        assert!(matches!(out.effects.last(), Some(Effect::Finished(r)) if r.message == "mounted"));
        assert_eq!(d.last_mount, "/media/USB");
        assert!(d.operation_path.is_empty());
        assert!(!d.open);
        d.apply(Action::Start {
            kind: Kind::Unmount,
            path: "/dev/usb".into(),
            target: "/media/USB".into(),
            open: false,
        });
        bind(&mut d, 6);
        d.apply(Action::OperationReady {
            id: 6,
            result: ResultData {
                ok: true,
                ..ResultData::default()
            },
        });
        assert_eq!(d.last_unmount, "/media/USB");
        assert_eq!(d.last_mount, "/media/USB");
    }
    #[test]
    fn failures_and_refusals_release_busy_state_without_poisoning_later_jobs() {
        let mut d = Device::new("[]");
        d.apply(Action::Refresh);
        bind(&mut d, 0);
        assert!(!d.loading);
        assert!(!d.error.is_empty());
        d.apply(mount());
        let out = d.apply(Action::Bound {
            epoch: d.epoch,
            id: 0,
        });
        assert!(d.operation_path.is_empty());
        assert!(matches!(out.effects.last(), Some(Effect::Finished(r)) if !r.ok));
        d.apply(mount());
        bind(&mut d, 8);
        d.apply(Action::Failed {
            id: 8,
            message: "denied".into(),
        });
        assert_eq!(d.operation_error, "denied");
        assert!(d.apply(Action::Refresh).accepted);
    }
    #[test]
    fn equivalent_json_and_duplicate_toggles_do_not_emit_changes() {
        let mut d = Device::new(r#"["usb"]"#);
        assert!(
            d.apply(Action::Json(r#"["usb","usb",7]"#.into()))
                .effects
                .is_empty()
        );
        assert!(
            d.apply(Action::Toggle {
                id: "usb".into(),
                enabled: true
            })
            .effects
            .is_empty()
        );
        assert!(
            d.apply(Action::Toggle {
                id: String::new(),
                enabled: true
            })
            .effects
            .is_empty()
        );
        assert_eq!(
            d.apply(Action::Toggle {
                id: "usb".into(),
                enabled: false
            })
            .effects
            .len(),
            1
        );
        assert_eq!(d.json, "[]");
    }
}
