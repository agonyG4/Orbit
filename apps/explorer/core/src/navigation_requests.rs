//! Request lifetime and visual metadata batching, independent of the Qt event loop.
use std::collections::{HashSet, VecDeque};
use std::rc::Rc;

const MAX_PATHS: usize = 64;
const MAX_BYTES: usize = 256 * 1024;

#[derive(Clone, Copy, PartialEq, Eq)]
#[repr(u8)]
pub(crate) enum Kind {
    List = 1,
    Search = 2,
    Recent = 3,
}

pub struct ContentRequest {
    pub(crate) id: u64,
    pub(crate) generation: u64,
    pub(crate) kind: Kind,
    pub(crate) path: Vec<u16>,
}

pub struct MetadataBatch {
    pub(crate) token: u64,
    pub(crate) paths: Vec<Rc<[u16]>>,
}

struct InFlight {
    token: u64,
    id: Option<u64>,
    generation: u64,
    paths: HashSet<Rc<[u16]>>,
}

#[derive(Default)]
pub struct Requests {
    pub(crate) generation: u64,
    active: Option<ContentRequest>,
    queue: VecDeque<(Rc<[u16]>, usize)>,
    queued_paths: HashSet<Rc<[u16]>>,
    in_flight: Option<InFlight>,
    next_token: u64,
}

impl Requests {
    pub(crate) fn begin(&mut self) -> u64 {
        self.generation += 1;
        self.generation
    }

    pub(crate) fn bind(&mut self, id: u64, generation: u64, kind: Kind, path: &[u16]) -> bool {
        if id == 0 || generation != self.generation {
            return false;
        }
        self.active = Some(ContentRequest {
            id,
            generation,
            kind,
            path: path.to_vec(),
        });
        true
    }

    pub(crate) fn cancel(&mut self) -> Option<ContentRequest> {
        self.active.take()
    }

    pub(crate) fn complete(
        &mut self,
        id: u64,
        expected: Option<Kind>,
        path: &[u16],
        searching: bool,
    ) -> Option<ContentRequest> {
        let active = self.active.as_ref()?;
        if id != active.id || expected.is_some_and(|kind| kind != active.kind) {
            return None;
        }
        let active = self.active.take()?;
        if active.generation != self.generation {
            return None;
        }
        if expected.is_some() {
            let context_matches = active.path == path
                && match active.kind {
                    Kind::List => !searching,
                    Kind::Search => searching,
                    Kind::Recent => path.iter().copied().eq("recent://".encode_utf16()),
                };
            if !context_matches {
                return None;
            }
        }
        Some(active)
    }

    pub(crate) fn clear_queue(&mut self) {
        self.queue.clear();
        self.queued_paths.clear();
    }

    pub(crate) fn offer(&mut self, path: &[u16], bytes: usize) {
        if path.is_empty()
            || bytes > MAX_BYTES
            || self.queued_paths.contains(path)
            || self
                .in_flight
                .as_ref()
                .is_some_and(|f| f.paths.contains(path))
        {
            return;
        }
        let path = Rc::<[u16]>::from(path);
        self.queued_paths.insert(Rc::clone(&path));
        self.queue.push_back((path, bytes));
    }

    pub(crate) fn has_queue(&self) -> bool {
        !self.queue.is_empty()
    }

    pub(crate) fn can_dispatch(&self) -> bool {
        self.in_flight.is_none() && self.has_queue()
    }

    pub(crate) fn reserve(&mut self, remote: bool) -> Option<MetadataBatch> {
        if remote || self.generation == 0 || !self.can_dispatch() {
            return None;
        }
        let mut paths = Vec::new();
        let mut bytes = 0;
        while paths.len() < MAX_PATHS {
            let Some((_, size)) = self.queue.front() else {
                break;
            };
            if bytes + size > MAX_BYTES {
                break;
            }
            let (path, size) = self.queue.pop_front()?;
            self.queued_paths.remove(path.as_ref());
            bytes += size;
            paths.push(path);
        }
        self.next_token += 1;
        let token = self.next_token;
        self.in_flight = Some(InFlight {
            token,
            id: None,
            generation: self.generation,
            paths: paths.iter().cloned().collect(),
        });
        Some(MetadataBatch { token, paths })
    }

    pub(crate) fn bind_metadata(&mut self, token: u64, id: u64) -> bool {
        let Some(active) = &mut self.in_flight else {
            return false;
        };
        if active.token != token || active.generation != self.generation || active.id.is_some() {
            return false;
        }
        if id == 0 {
            self.in_flight = None;
            return false;
        }
        active.id = Some(id);
        true
    }

    pub(crate) fn finish_metadata(&mut self, id: u64) -> Option<u64> {
        if self.in_flight.as_ref()?.id != Some(id) {
            return None;
        }
        self.in_flight.take().map(|flight| flight.generation)
    }

    pub(crate) fn cancel_metadata(&mut self) -> u64 {
        self.clear_queue();
        self.in_flight.take().and_then(|f| f.id).unwrap_or_default()
    }
}
#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn responses_must_match_the_active_request_and_context() {
        let mut state = Requests::default();
        let path: Vec<u16> = "/folder".encode_utf16().collect();
        let first = state.begin();
        assert!(state.bind(10, first, Kind::List, &path));
        assert!(
            state
                .complete(10, Some(Kind::Search), &path, false)
                .is_none()
        );
        assert!(state.complete(9, Some(Kind::List), &path, false).is_none());
        let second = state.begin();
        assert!(!state.bind(11, first, Kind::List, &path));
        assert!(state.bind(12, second, Kind::Search, &path));
        assert!(state.complete(10, Some(Kind::List), &path, false).is_none());
        assert_eq!(
            state
                .complete(12, Some(Kind::Search), &path, true)
                .unwrap()
                .generation,
            second
        );
        assert!(
            state
                .complete(12, Some(Kind::Search), &path, true)
                .is_none()
        );
    }

    #[test]
    fn latest_visible_queue_excludes_in_flight_paths_and_keeps_order() {
        let mut state = Requests::default();
        state.begin();
        state.offer(&[1], 1);
        let first = state.reserve(false).unwrap();
        assert!(state.bind_metadata(first.token, 10));
        state.offer(&[2], 1);
        state.clear_queue();
        for key in [4, 1, 3, 4] {
            state.offer(&[key], 1);
        }
        assert!(state.reserve(false).is_none());
        assert!(state.finish_metadata(9).is_none());
        assert_eq!(state.finish_metadata(10), Some(state.generation));
        assert_eq!(
            state.reserve(false).unwrap().paths,
            [Rc::from([4]), Rc::from([3])]
        );
    }

    #[test]
    fn metadata_respects_byte_and_count_limits_and_invalidates_reservations() {
        let mut state = Requests::default();
        state.begin();
        state.offer(&[100], 256 * 1024 + 1);
        state.offer(&[101], 256 * 1024);
        for key in 1..=65 {
            state.offer(&[key], 1);
        }
        assert!(state.reserve(true).is_none());
        let first = state.reserve(false).unwrap();
        assert_eq!(first.paths, [Rc::from([101])]);
        assert!(state.bind_metadata(first.token, 11));
        assert_eq!(state.finish_metadata(11), Some(state.generation));
        let second = state.reserve(false).unwrap();
        assert_eq!(second.paths.len(), 64);
        assert_eq!(state.cancel_metadata(), 0);
        assert!(!state.bind_metadata(second.token, 12));
        assert!(state.reserve(false).is_none());
    }
}
