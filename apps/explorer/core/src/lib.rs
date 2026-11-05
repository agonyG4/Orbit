//! Qt-independent Explorer policies and desktop services with synchronous C interfaces.

mod desktop;
mod desktop_ffi;
mod ffi;
mod mime_apps;
mod recent;
mod recent_ffi;
mod selection;
mod thumbnail_policy;
mod thumbnail_policy_ffi;

pub use thumbnail_policy_ffi::*;

pub use desktop_ffi::*;
pub use ffi::*;
pub use recent_ffi::*;
