//! Validates utility replies and exposes their dynamic data for Qt projection.
use crate::ExplorerCoreString;
use crate::backend_protocol::{array, free, owned, strip_bom, view};
use serde_json::Value;

#[derive(Default)]
pub struct Utility {
    nodes: Vec<Node>,
    error: String,
}

struct Node {
    key: String,
    value: Value,
    end: usize,
}

fn flatten(nodes: &mut Vec<Node>, key: String, value: Value) {
    let index = nodes.len();
    nodes.push(Node {
        key,
        value: Value::Null,
        end: 0,
    });
    let value = match value {
        Value::Array(values) => {
            for value in values {
                flatten(nodes, String::new(), value);
            }
            Value::Array(Vec::new())
        }
        Value::Object(values) => {
            for (key, value) in values {
                flatten(nodes, key, value);
            }
            Value::Object(Default::default())
        }
        scalar => scalar,
    };
    nodes[index].value = value;
    nodes[index].end = nodes.len();
}

fn decode(input: &[u8]) -> Result<Utility, String> {
    let value: Value = serde_json::from_slice(strip_bom(input.trim_ascii()))
        .map_err(|error| format!("JSON parse failed: {error}"))?;
    if !value.is_object() {
        return Err("utility result must be a JSON object".into());
    }
    if !value["ok"].is_boolean() || !value["operation"].is_string() {
        return Err("utility result has incompatible fields".into());
    }
    Ok(from_value(value))
}

pub(crate) fn from_value(value: Value) -> Utility {
    let mut decoded = Utility::default();
    flatten(&mut decoded.nodes, String::new(), value);
    decoded
}

#[repr(C)]
pub struct UtilityNode {
    key: ExplorerCoreString,
    string: ExplorerCoreString,
    end: usize,
    integer: i64,
    number: f64,
    kind: u8,
}

free!(explorer_backend_utility_free, Utility);

/// # Safety
/// Input must be readable during the call.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_utility_decode(
    input: ExplorerCoreString,
) -> *mut Utility {
    let result = unsafe { array(input.data, input.len) }
        .ok_or_else(|| "invalid input".to_owned())
        .and_then(decode);
    owned(Some(result.unwrap_or_else(|error| Utility {
        error,
        ..Utility::default()
    })))
}

/// # Safety
/// Reply must be live; the view borrows until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_utility_error(
    decoded: *const Utility,
) -> ExplorerCoreString {
    view(unsafe { &*decoded }.error.as_bytes())
}

/// # Safety
/// Reply must be live; views borrow until free.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn explorer_backend_utility_node(
    decoded: *const Utility,
    index: usize,
) -> UtilityNode {
    let node = unsafe { &*decoded }.nodes.get(index);
    let mut out = UtilityNode {
        key: view(&[]),
        string: view(&[]),
        end: index,
        integer: 0,
        number: 0.0,
        kind: 0,
    };
    if let Some(node) = node {
        out.key = view(node.key.as_bytes());
        out.end = node.end;
        out.kind = match &node.value {
            Value::Null => 0,
            Value::Bool(value) => {
                out.integer = i64::from(*value);
                1
            }
            Value::Number(value) => {
                if let Some(integer) = value.as_i64() {
                    out.integer = integer;
                    2
                } else {
                    out.number = value.as_f64().unwrap_or_default();
                    3
                }
            }
            Value::String(value) => {
                out.string = view(value.as_bytes());
                4
            }
            Value::Array(_) => 5,
            Value::Object(_) => 6,
        };
    }
    out
}
