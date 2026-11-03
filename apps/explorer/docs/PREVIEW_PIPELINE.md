# Explorer Preview Pipeline

Explorer has two related but independent visual-metadata paths:

1. Native icon resolution produces synchronous theme and file-icon URLs for
   QML.
2. Native thumbnail scheduling produces asynchronous previews for visible
   local files and the selected item.

The QML layer owns presentation geometry, selection, drag behavior, and the
debounce timers around visibility changes. It does not own thumbnail
generation, directory-offset warming, extension allowlists, cache paths, or
retry policy.

The details sidebar (`showPreview`) and folder thumbnails (`previewsEnabled`)
are independent. Hiding the sidebar must not disable thumbnail scheduling or
thumbnail rendering in the grid/list. Thumbnails are enabled by default for
local files. `previewsEnabled` is persisted in explorer.conf and controls grid/list
rendering, viewport generation and automatic preparation. The selected-item
panel can request a thumbnail independently while its own `showPreview` option
is enabled.

## Returning to a local directory

Navigation retains snapshots of recently visited local directories, including
already hydrated icons and thumbnail URLs. On return, it restores the snapshot
in the current generation immediately and re-lists the directory in the
background. The visible view stays available rather than clearing to Loading.
Fresh results replace the listing; thumbnail URLs survive only when the path,
mtime, size and symlink state still match. An existing higher-tier cached
thumbnail is kept when fresh metadata offers an original-image URL or a lower
tier, preventing a cache-to-original downgrade and redundant decoding. Higher
incoming tiers and changed sources still replace it; a deleted old cache file
cannot override a fresh nonempty URL. Listing errors clear the snapshot.

The cache is partitioned by path, hidden-file preference, sort order, folders
first and thumbnail preference. It retains at most eight directories and
20,000 rows total, skipping individual directories larger than 5,000 rows.
Search, Recent, Trash and remote listings are excluded. A refreshed directory
that turns out to be remote invalidates any earlier local snapshot.

## Rapid scrolling and decoded image reuse

The icon view virtualizes individual rows rather than materializing an entire
date group through one Repeater. Only rows near the viewport have live tiles.
Metadata arrival updates those tiles in place, coalesced over a 16 ms interval;
it does not replace a nested group model or clear Image sources. Viewport
thumbnail requests are throttled at 80 ms and continue during scrolling.

Ordinary mouse-wheel and touchpad input is delegated to ListView, including
the system wheel-scroll-lines preference and default flick physics. Only
Ctrl+wheel is intercepted for zoom; no tile-height multipliers override the
system scroll distance.

`ThumbnailImageProvider` keeps a process-wide, least-recently-used cache of
decoded QImages with a 64 MiB cost limit. Misses decode asynchronously. Both grid and list use the same provider. The view asks
`AppState.canLoadThumbnailSynchronously`: resident pixels and bounded standard
cache PNGs can load immediately, including after a process restart or memory
cache eviction. Disk candidates must carry a recognized cacheTier, be PNGs no
larger than 1 MiB and at most 1024 pixels per dimension. Other originals, large
or invalid cache candidates keep decoding asynchronously. This removes the
loader-queue delay for already generated small thumbnails without putting
full-resolution photo decoding on the GUI thread.
The key includes the full versioned thumbnail URL, PNG mtime/size and physical
decode size. A returning row can reuse decoded pixels even after Qt releases
its delegate. Changed sources and decode sizes cannot reuse an older image.
This cache holds decoded CPU images; it does not claim to pin GPU textures.
Section rows are updated in place on refresh, so a refresh with an unchanged
layout keeps existing tiles and their Images.

Runtime regression tests load the actual icon view, verify bounded tile counts
for a 1,000-file group while oscillating the scroll position, and verify that a
thumbnail arrival preserves the existing tile and renders through the provider.
They also verify that returning to a cached folder shows its thumbnails without
a Loading frame and that a backend refresh keeps the same tile.

## Lifecycle

NavigationController advances a preview generation whenever the active
directory, search result, tab, remote-directory state, or refreshed model
changes. It forwards that generation and the remote-directory flag to
PreviewController. The controller clears queued viewport and selected-item
intents at the boundary and rejects results from older generations.

The grid and list views discover their visible source-index range. After an
80 ms quiet period they send the exact range and a physical decode target
through:

    AppState.requestVisibleThumbnailRange(first, last, physicalTarget)
    AppState.scheduleVisibleFileVisualMetadata(first, last)

The two calls intentionally remain separate. Thumbnail generation is
filesystem/process work; visual metadata hydration is a bounded GIO request
that supplies icon names, custom icon files, and emblems. A thumbnail result
must not wait for icon metadata, and metadata hydration must not start
thumbnail generation.

The selected-item panel sends a path, rather than a model offset:

    AppState.requestSelectedThumbnail(selectedPath, physicalDecodeSize(320))

Selected work has priority over ordinary viewport prefetch and uses the same
generation and source-version validation. The panel shows filePreviewUrl only
after native work returns it; before then, the regular file icon remains
visible. Direct arbitrary local URLs are not treated as a ready selected
preview, so unsupported video and document types remain on their icon.

## Controller admission and queueing

PreviewController is the only native scheduler. It admits local,
non-directory, non-remote, non-metadata-limited entries. Entries with a
sufficient preview, a matching request already in flight, or a source-version
backoff are skipped. The visible queue is replaced by the newest viewport
range, preserving model order and removing duplicates. A selected intent is
merged independently and dispatched first.

Normally only one thumbnail-batch request is in flight. A scroll update does
not terminate a running ImageMagick or FFmpeg process: the next result is
checked against its generation and the current model entry, and stale work is
discarded. This avoids orphaning child processes while ensuring an obsolete
directory cannot receive a preview.

Each batch is bounded to 32 unique paths and the encoded argument payload is
bounded to 256 KiB. A path already in flight suppresses an equal or smaller
target, while a larger latest viewport or selected target remains as one
follow-up intent and is dispatched after the current batch finishes. The Rust
worker captures the source mtime and size before generation. A result is applied immediately through
DirectoryModel::updatePreview, so a newly generated video thumbnail appears
without relisting the directory.

ready, generated, cached, and direct results are accepted when their local URL
and source version still match. A direct result is used for a source already
inside the shared thumbnail tree and is never written back as another
thumbnail. deferred results carry explicit retryable, retryAfterMs, and reason
fields; recently modified files use the remaining cool-off duration and share
one controller timer. Unreadable files return terminal unavailable state and
are suppressed by source version without timer polling. failed results are
retained in bounded source-version state and do not create a timer-driven retry
loop. A changed mtime or size gives the source a new identity and makes it
eligible again.

## Freedesktop thumbnail cache

The canonical cache is the shared XDG thumbnail tree:

    $XDG_CACHE_HOME/thumbnails/
      normal/       up to 128 px
      large/        up to 256 px
      x-large/      up to 512 px
      xx-large/     up to 1024 px
      fail/
        orbit-explorer-<package-version>/<MD5>.png

When XDG_CACHE_HOME is not set, the cache falls back to
$HOME/.cache/thumbnails. Explorer does not write the retired
~/.cache/explorer/thumbnails tree and does not delete or migrate existing
files there.

The filename is the lowercase MD5 of the canonical local file:// URI with
.png appended. Canonicalization occurs before hashing so equivalent local
path spellings share one cache identity while spaces, #, and non-ASCII
characters retain standard URI escaping.

The smallest tier satisfying the physical target is selected. A valid larger
tier can satisfy a smaller request and is reused. Every accepted PNG must
contain matching Thumb::URI and Thumb::MTime; Thumb::Size is checked when
present, and the complete PNG frame is decoded before reuse. Thumb::Mimetype
is descriptive and does not reject an otherwise valid thumbnail.
Explorer-generated files also carry Software and are stored as non-interlaced
8-bit RGBA PNGs. Sources contained by the resolved global thumbnail root,
including failure and temporary subtrees, are displayed directly without
recursive generation or failure-cache writes.

The cache root, every tier, and the versioned failure directory are mode 0700;
staging and installed PNG files are mode 0600. Directories and staging files
are created privately before any generator runs. Writes encode metadata into
a same-directory temporary file ending in .png and atomically rename it into
place. Failure entries use the same metadata path and therefore become
invalid automatically when the source mtime or size changes.

Before generation, the backend checks both Explorer's standard cache
locations and the public GIO thumbnail attributes:

    thumbnail::path-normal    thumbnail::is-valid-normal
    thumbnail::path-large     thumbnail::is-valid-large
    thumbnail::path-xlarge    thumbnail::is-valid-xlarge
    thumbnail::path-xxlarge   thumbnail::is-valid-xxlarge
    thumbnail::failed-*

Private GVfs metadata is not parsed. The ordinary directory listing remains
cheap and does not spawn a generator or perform per-row GIO thumbnail
generation. The interoperability test runs Orbit's real thumbnail-batch
writer in a separate process, then runs a separate GIO probe with an isolated
XDG cache home and verifies that GIO discovers that exact produced PNG without
injecting file attributes.

## Generator and failure policy

The supported native generator paths are the existing local image and video
capabilities:

- ImageMagick handles raster images and SVG, with aspect-ratio preservation.
- FFmpeg extracts a frame from local video files and scales it into the
  selected square target.
- Poppler's optional `pdftoppm` renders only the first PDF page into the existing
  private staging file. Missing renderer or invalid PDF retains the file icon
  through the existing failure policy. Cached PDFs and videos are discoverable
  by ordinary listings just like cached images.

Explorer does not execute arbitrary .thumbnailer programs. Office and general
document thumbnailers remain unsupported.
Generation uses one process-wide Rayon pool with at most four workers. A
single item failure is encoded in that item's result; it does not fail the
whole batch.

Recently modified files return retryable deferred before a generator starts;
the result includes the actual remaining three-second cool-off. An unreadable
source returns non-retryable unavailable, does not read or create cache state,
and does not create a persistent failure entry. A failed generation records a
standard fail entry under the versioned fail directory for the current source
version. The controller's in-memory failure state and the shared failure entry
both suppress repeated work until the source changes. Deferred work carries
its source version and selected intent, and is retried through one earliest
deadline timer. Broken symlinks remain visible as ordinary model/icon entries
but are never admitted to thumbnail generation.

## Physical pixels and DPR

QML geometry remains in device-independent pixels. Each visual surface
computes:

    effectiveDpr = clamp(Window.window.devicePixelRatio, 0.5, 4.0)
    physicalSize = max(1, ceil(logicalSize * effectiveDpr))

When no window is attached, Screen.devicePixelRatio is used. Grid, list,
preview-panel, sidebar, icon, emblem, and drag images use physical source
sizes. Their visible width and height remain logical so the UI does not grow
when a high-DPI screen requests a sharper asset.

Icon source URLs carry the logical size and DPR. The service uses DPR to
choose Freedesktop Scale=1 or Scale=2 assets and includes it in rendered
cache identity. The provider uses QML's physical requested size for raster
decode and sets the returned image DPR. This prevents a 2x icon from
colliding with its 1x counterpart while retaining the theme's logical
appearance.

## Remote and metadata-limited entries

The pipeline is local-only. Remote-directory entries, remote paths, and
metadata-limited entries are not sent to the local thumbnail worker. They
retain their ordinary icon behavior. The same rule is applied natively by
the controller and backend; QML only performs the lightweight admission
check needed to avoid requesting an obviously ineligible selected item.

## Debugging checklist

When a preview does not appear, inspect the following in order:

1. Confirm the selected model generation and the entry's current mtime/size.
2. Confirm the path is local, regular, and not metadata-limited.
3. Inspect the thumbnail-batch item status and sourceVersion.
4. Check the requested physical target and selected Freedesktop tier.
5. Validate Thumb::URI, Thumb::MTime, and optional size/MIME metadata in
   the candidate PNG.
6. Confirm the result generation still matches the current navigation model.

The expected behavior for a rejected item is visible in its status:
unsupported means the backend has no supported generator capability,
deferred means the file is still changing and is retryable,
unavailable means the source cannot currently be read and is not polled,
direct means the source is already a cache thumbnail, and failed means
generation failed or a source-version-scoped failure entry was found.

## Adaptive background preparation

Preparation runs while Explorer is open. This is a thumbnail cache warmer,
not a full-text search index or a system-wide always-running daemon. The view
menu exposes “Mostrar conteúdo nos ícones” and current-folder modes automatic,
always prepare, and only on open. Most-specific ancestor overrides win;
automatic removes the exact override and inherits parent/default policy.
The toggle leaves existing disk thumbnails intact. Its current value is saved
in explorer.conf; history and folder overrides are atomically stored in
$XDG_STATE_HOME/Astrea/explorer/thumbnail-preparation.json (owner-only access).

XDG Documents, Pictures and Movies are baseline roots. Empty locations, / and
the entire home directory are never inferred as baseline roots. Other local
folders earn one visit per UTC date after two seconds of successful navigation
dwell. Refreshes and repeated same-day visits add no weight. A 28-day bounded
history uses seven-day exponential half-life: three distinct visit days and
score >=2.5 promote a folder; score <0.75 removes its automatic preparation.
This hysteresis avoids rapidly toggling folder membership. At most 16 learned
roots, 512 visit records and 512 explicit overrides are kept. Expired folders
leave the background list without deleting their cached thumbnails.

The controller waits five seconds after foreground activity and never starts
a background batch while navigation or selected/visible thumbnail work is
pending. It submits one batch of at most four paths at 256 physical pixels,
yielding for 500 ms between batches. Already-running generators finish normally;
a new foreground request can wait for that bounded current batch. Existing
source version and Freedesktop cache validation decide whether rendering is
needed. Selection/viewport results retain their normal generation checks;
background results only warm disk and never mutate a listing from another folder.

Enumeration runs on a Qt Concurrent worker with copied policy state and an
atomic cancellation flag. Passes inspect at most 4096 entries, traverse at most
four levels below a root and queue at most 256 directories. The 512 candidate
window prioritizes recent files initially and rotates on later scans; roots
are scheduled by oldest due time to avoid starvation. Each root is revisited
after ten minutes. These budgets make preparation best-effort: large or deep
libraries may still generate some thumbnails only when opened.

Hidden children, symlinks, unsupported types, the shared thumbnail-cache tree,
network/unknown filesystems, USB and removable block devices are excluded from
background traversal. Explicit folder modes do not bypass those eligibility
checks. The main view keeps its existing on-demand behavior for other folders.
Disabling thumbnails cancels queued/scanning background work; a completed scan
from the disabled lifecycle is discarded. No second thumbnail cache is created.

## Restoration regressions (2026-11-03)

Cold restart previously queued ready PDF PNGs on the asynchronous loader unless
a cold-navigation cover happened to be active. Returning directory refreshes
could also replace a better cached image URL with a nonempty direct-original
URL. Hydration discarded filePreviewTier, causing avoidable thumbnail-batch
requests in a new generation. Those three boundaries now retain and reuse the
available representation. Initial cache lookup also accepts an xx-large-only
entry; it no longer falls back to the original solely because no smaller tier
exists.

Regression tests exercise cold disk-only PDFs and return visits after evicting
both Qt's unreferenced pixmaps and the provider's decoded cache, in grid and
list. They also cover changed sources, missing old thumbnails, bounded PNG
admission, asynchronous originals and acceptance of a higher-resolution result.
No additional startup delay or larger RAM budget is used to hide the issue.

Reference comparison: Nautilus' nautilus-image.c uses a per-file texture cache,
checks source mtime before reuse and consults the disk thumbnail cache before
creation. Its widget distinguishes loading attributes, loading a thumbnail and
fallback states. Explorer retains its existing Qt provider and byte budget;
the same useful principle is applied at the listing/decode boundary: preserve
valid representations and avoid returning to an original unnecessarily.
https://github.com/GNOME/nautilus/blob/main/src/nautilus-image.c

## Recycled-cell preview ownership

A ready Image does not necessarily emit another statusChanged when a new
cached source also resolves immediately to Ready. On navigation between two
warm folders, reused grid/list cells can receive their new preview URL before
their itemPath alias updates. Assigning shownPreviewPath only in statusChanged
can leave Ready pixels owned by the previous folder indefinitely, so the theme
fallback remains visible despite the correct thumbnail being loaded.

Each view now synchronizes preview ownership after the delegate bindings settle
on source reload and path changes. It accepts readiness only when the actual
Image source matches the current expected provider URL. Asynchronous upgrades
for the same file retain their previous pixels; a different file cannot inherit
the old image's readiness. This changes presentation state without restarting
decodes, clearing caches or adding a timed delay.

The sidebar regression navigates through AppState.navigateTo between two
already populated image folders, then returns and refreshes. It checks every
visible file's model path, image source, Ready status and visible preview in
both grid and list. Pooled list cells and section headers are excluded from
the visible-file assertion. The old QML failed with status=Ready and
shownPreviewPath pointing at the other folder.
