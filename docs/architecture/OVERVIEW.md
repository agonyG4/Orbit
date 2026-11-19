# Orbit architecture

Orbit has one active production application: Explorer. The source tree is
organized by ownership rather than by the historical AstreaOS filesystem
image.

Explorer's [CMakeLists.txt](../../apps/explorer/CMakeLists.txt) defines the app and
loads the native targets next to their code in `src/`. The `cmake/` directory
contains Rust integration, runtime staging, and install rules. C++ and parity
test targets live alongside their test sources.

## Ownership

- QML owns presentation, layout, delegates, animation, and transient visual
  state.
- C++/Qt owns application lifecycle, the QML engine, native services, state,
  navigation, selection adapters, settings, controllers, filesystem orchestration,
  recent state, and portal integration. `AppStateFacade` is a stable QML
  projection; `ExplorerSettingsController`, `SidebarFavoritesController`,
  `ArchiveController`, and the other controllers own their domains.
- Explorer has one supported native state boundary:
  `NativeAppState -> AppState.qml -> presentation`. `AppState.qml` imports
  `Astrea.Explorer.Native 1.0` directly and retains only the active
  presentation state objects for file operations, preview, and devices.
- `apps/explorer/backend` owns the Rust filesystem backend and its existing
  worker and JSON contracts.
- `apps/explorer/core` owns selection rules, thumbnail preparation policy,
  Recent source processing/state transitions, desktop catalogs and MIME/XDG
  policies, navigation/tab history and preview scheduling in Rust. C++ adapters expose them
  to Qt through synchronous C ABIs.
  Policy copies clone Rust state so background scans use independent snapshots;
  Qt handles atomic policy file writes and permissions, while Rust owns JSON
  validation, path rules, visit history, ranking, and promotion decisions.
  Recent reads bounded Finder JSON, reverse launch JSONL, and XBEL in Rust;
  Rust also normalizes live access records, selects merge indices, serializes persisted records and gates load
  generations/pending saves. Qt retains complete `DirectoryEntry` projections,
  worker dispatch/signals, atomic writes and native URL/date/catalog conversions.
  Desktop discovery, INI value decoding, desktop IDs, XDG search order and MIME
  association/default edits also live in Rust. The MIME Qt adapter preserves the
  existing QLockFile protocol and rereads preferences under that lock before
  preparing Rust edits and committing through QSaveFile. Imported catalogs are
  cached until the Qt catalog source changes; QHash keys and application IDs are
  retained separately at the native boundary.
  Open With keeps discovery epochs, candidate ordering, selection and launch
  feedback in Rust. Qt supplies case-folded display names, projects the
  catalog entries for QML and invokes the launch service.
  Windows launch tracking, bounded launcher output and LaunchRecord validation
  live in Rust. Qt checks native launcher availability, forwards process
  events and exposes the resulting state to QML.
  The Rust backend protocol core builds commands, frames persistent worker
  messages, and aggregates streamed payloads by request. Rust owns the worker
  queue, request lifecycle, terminal error policy, output capture limits,
  progress replay and recovery from partial process output. It decodes listings,
  devices, operation events, directory metrics and utility replies. Qt projects
  those replies into its model types, dates, URLs and dynamic JSON objects and
  owns process I/O, timers and typed UI signals.
  Navigation paths, per-tab history, active tab selection and stable IDs belong
  to the Rust navigation core. Its atomic snapshots populate read-only Qt
  projections before ordered notifications. Content dispatch epochs discard
  superseded continuations during reentrant Qt callbacks, while tab moves and
  inactive closes preserve pending listings. The Rust listing cache owns exact
  path and listing-option keys, the displayed identity, LRU order and row
  limits. Qt holds the rows by slot, applies Rust evictions before reusing a
  slot, and handles cached presentation. Rust also tracks the active listing,
  search or Recent request and rejects stale completions. It keeps the latest
  visible metadata queue, deduplicates paths and reserves one bounded batch at
  a time. Qt reads the model, runs timers, calls the backend and applies accepted
  responses. Rust also owns the remote listing state, classifies remote and virtual locations and decides
  whether the directory watcher should run. Qt parses URL schemes and operates
  the native watcher.
  The facade uses Rust for directory metrics and network request state, stale
  event filtering, selected-item lookup, and trash routing. Qt reads native
  paths and model rows, dispatches service calls and emits property
  notifications.
  Explorer settings defaults, zoom normalization and change detection live
  in Rust. Qt keeps the settings projection, existing INI storage, signals
  and bindings to navigation and device controllers.
  Rust selects the startup mode, initial folder source and runtime root,
  validates the resource layout and determines which launch modes are
  available. Qt supplies native paths and filesystem probes, then loads
  the selected QML and import paths.
  Rust owns portal startup option parsing, request lifetime and selection rules. Qt
  projects the dialog state and checks the selected paths on the filesystem.
  Rust handles search state, breadcrumbs, listing options, readiness decisions
  and recent projection order. Open With lookup precedence also lives in Rust;
  Qt supplies native file probes and catalog entries.
  It also owns thumbnail scan bounds, eligibility, scheduling, ranking,
  visit confirmation, per-folder scan progress, decoded-cache keys, admission
  and downscale decisions, and which previews survive a listing refresh. Qt enumerates
  storage, checks local cache files, decodes and caches images, and applies
  the retention plan to model rows. Rust filters directory watcher events
  and supplies the debounce interval; Qt registers filesystem watches and
  runs the timer. Startup trace timing and first-frame deduplication live in
  Rust; Qt observes frames and writes the log. Favorite drag
  transactions keep their active identity in Rust while Qt moves and restores
  model rows.
  Launch arguments, wallpaper provider selection, utility request routing,
  request tracking and startup language fallback are Rust policies. Qt
  dispatches processes, reads catalog files and emits the resulting signals.
  Preview queues, selected-file priority, batch limits, in-flight generations,
  source-version suppression and retry deadlines belong to the Rust preview
  core. Qt supplies current rows and time, runs timers/backend requests and
  applies accepted URLs to the model. Batches are reserved before backend calls;
  independent response snapshots and lifecycle epochs reject stale continuations
  after reentrant model updates, even when a reset reuses a public generation.
  Sidebar favorite parsing, lexical path normalization, built-in/custom merging,
  XDG user-directory interpretation, hidden-default filtering and persistence
  decisions live in Rust. Immutable snapshots retain unknown JSON metadata and
  original built-in identities when XDG paths overlap. Qt supplies settings,
  environment/file text and native QVariant number conversion, projects model
  rows, previews drags and writes accepted edits with native JSON formatting.
  Archive naming/format validation, capability matching, operation properties,
  password/conflict continuations and transport/logical request identities live
  in the Rust archive core. Qt caches read-only projections and dispatches owned
  ordered effects to the archive service. Jobs are reserved before dispatch;
  lifecycle epochs reject obsolete bindings, and terminal cleanup commits before
  signals so reentrant starts retain their own request and continuation state.
  Device refresh/mount/unmount/remount state, request identity, mount history,
  errors and auto-mount IDs belong to the Rust device core. Settings and runtime
  use one JSON policy with Qt UTF-16 ordering. Qt retains complete DeviceEntry
  rows, updating accepted rows before notifications. Reservations prevent starts
  from overlapping during callbacks; refused/zero IDs release busy state, and
  detached completions remain deliverable when a callback starts another job.
  Rust selects clipboard image fallback formats, serializes encoded file URLs
  for transfers and drag-and-drop, and picks the first free name for pasted
  images. Qt encodes URLs, probes the destination and writes the PNG.
  File-operation clipboard intent, cut toggles/reconciliation, conflicts,
  request construction, progress and terminal state live in Rust. Qt performs
  clipboard/image I/O and supplies native filesystem probe observations. Owned
  effects reserve/bind starts and preserve detached results; clipboard revisions
  protect newer user intent, and partial moves remove only confirmed job sources.
  Conflict continuation preserves move mode and captures rename before UI reset.
  DirectoryModel path identity, first-row lookup, generations and batch row
  plans belong to a Rust index keyed by exact native UTF-16 code units. Qt keeps
  entries/conversions and role/model notifications. Prepared replacements commit
  inside guarded resets; descending removals maintain live row ranks between
  notifications and compact once per batch. Lifecycle epochs stop stale metadata
  plans after reentrant structural changes, including same-generation resets.
- `services/launch` owns `astrea-launch`.
- `services/filechooser-portal` owns the D-Bus file chooser portal.

Shared UI is exposed as real QML modules:

```qml
import Astrea.Components 1.0 as UI
import Astrea.Files 1.0 as AstreaFiles
import Astrea.I18n 1.0 as AstreaI18n
```

The public wrapper files in `Astrea.Components` remain part of the module API;
categorized implementations sit below them.

## Dependency direction

Explorer QML depends on the shared QML modules and the native `Astrea.Explorer`
projection. C++ owns the engine and native services, and invokes the Rust
components through executable protocols and the `explorer_core` C ABI. Rust
services do not depend on QML or C++ implementation details.

There are no production source-tree compatibility symlinks. All shared QML is
copied into the development runtime staging area and installed as real files.
The retired AppState adapters and dead navigation/selection/recent shims are
not part of the runtime manifest.

## Source and installed layouts

Development output is staged below the CMake build tree at
`build/<configuration>/apps/explorer/runtime/Astrea`. Canonical source QML
modules are available under `shared/qml/Astrea/` and the Explorer source tree;
the staged runtime may retain compatibility paths under `Core/components`,
`Features/Files`, and `System/i18n` so existing installed consumers keep their
contract. No validator or production source depends on those compatibility
paths.

Installed output is rooted at `${prefix}/share/Astrea` and contains the same
runtime layout. The Explorer binary resolves roots in this order:

1. explicit `ASTREA_ROOT`;
2. `${prefix}/share/Astrea` derived from the executable;
3. the configured development staging root;
4. `${HOME}/.local/share/Astrea`;
5. a diagnostic failure.

The clean-install gate removes both explicit and development overrides, which
proves that installed-prefix resolution is sufficient.

## Legacy boundary

`old/` is preserved source only. It is not included by the root CMake project,
Cargo workspace, runtime staging, or installation. Generated compiler and
Python cache output is not stored there.
