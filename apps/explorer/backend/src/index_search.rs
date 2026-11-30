//! Folder search through the Astrea file index (astrea-indexd, like Finder
//! searching through Spotlight): names and document contents, plus filters
//! such as `kind:pdf` or `date:week`, without walking the tree.
//!
//! Used only when the index can answer for the folder: the daemon runs (it is
//! not started on demand), has finished its crawl, and indexes the folder
//! itself. Otherwise the caller walks the folder by name.

use gio::glib::{Variant, VariantDict, VariantTy};
use gio::prelude::*;
use std::path::{Path, PathBuf};

const SERVICE: &str = "org.astrea.Index";
const OBJECT: &str = "/org/astrea/Index";
const INTERFACE: &str = "org.astrea.Index1";
const TIMEOUT_MS: i32 = 3_000;

/// Paths of the indexed items under `folder` matching `query`, best first.
/// `None` when the index cannot answer for `folder`.
pub fn search(folder: &Path, query: &str, limit: u32) -> Option<Vec<PathBuf>> {
    let folder = folder.to_str()?.trim_end_matches('/');
    if folder.is_empty() || folder.contains('"') || query.trim().is_empty() {
        return None;
    }
    let bus = gio::bus_get_sync(gio::BusType::Session, None::<&gio::Cancellable>).ok()?;
    let call = |method: &str, arguments: Variant, reply: &str| {
        bus.call_sync(
            Some(SERVICE),
            OBJECT,
            INTERFACE,
            method,
            Some(&arguments),
            Some(VariantTy::new(reply).ok()?),
            gio::DBusCallFlags::NO_AUTO_START,
            TIMEOUT_MS,
            None::<&gio::Cancellable>,
        )
        .ok()
    };

    let status = VariantDict::new(Some(&call("Status", ().to_variant(), "(a{sv})")?.child_value(0)));
    if status.lookup::<String>("state").ok()?? != "ready" {
        return None;
    }
    let roots: String = status.lookup("roots").ok()??;
    let is_root = roots.split(':').any(|root| root.trim_end_matches('/') == folder);
    if !is_root {
        let info = call("Info", (folder,).to_variant(), "(a{sv})")?;
        if info.child_value(0).n_children() == 0 {
            return None; // outside the roots, hidden or excluded
        }
    }

    let reply = call(
        "Search",
        (format!("in:\"{folder}\" {query}"), limit).to_variant(),
        "(aa{sv})",
    )?;
    let hits = reply.child_value(0);
    Some(
        (0..hits.n_children())
            .filter_map(|index| {
                VariantDict::new(Some(&hits.child_value(index)))
                    .lookup::<String>("path")
                    .ok()
                    .flatten()
                    .map(PathBuf::from)
            })
            .collect(),
    )
}
