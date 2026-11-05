//! Qt-independent Explorer selection and thumbnail policies with a synchronous C interface.

mod ffi;
mod selection;
mod thumbnail_policy;
mod thumbnail_policy_ffi;

pub use thumbnail_policy_ffi::*;

pub use ffi::*;
