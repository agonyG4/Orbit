# Testing Orbit

The normal qualification workflow is:

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug --output-on-failure
cargo test --workspace --locked
python3 -m unittest discover -s apps/explorer/tests/qml -p 'test*.py'
python3 -m unittest discover -s shared/tests/i18n -p 'test*.py'
python3 tools/i18n/validate_i18n.py
python3 tools/verification/verify_orbit_source_gate.py
python3 tools/verification/verify_explorer_clean_install.py
```

CTest covers the native controllers, runtime resolver, QML compatibility
boundary, Rust service integration, and shadow-parity fixtures. The Rust
workspace command covers the Explorer backend, launcher, and portal packages.
The Python suite checks the QML source contract without requiring a display.
The shared i18n suite validates the canonical module helper and the validator
checks every active Explorer/shared QML translation reference against both
catalogs.

The shared Components NotificationClient contract test has a pre-existing
`astrea-notify` contract mismatch. It remains a separately tracked baseline
issue and is intentionally outside this structural-reset closure.

The source gate is a permanent structural check: it rejects the retired
migration tree, uppercase legacy boundary, generated files, source symlinks,
historical runtime paths, and missing canonical ownership directories.

The clean-install gate builds from the Orbit root into a temporary build tree,
installs into a temporary prefix, isolates HOME and XDG state, rejects cache
leakage, and runs both normal and portal `--self-test` modes with runtime
overrides removed.

### Directory index microbenchmark

The ignored `directory_index::tests::lookup_benchmark` test compares indexed
lookup with a linear scan using identical UTF-16 paths, 256 queries (about 80%
hits), and five alternating rounds. It reports lookup medians and one index
construction cost for 1k, 10k and 100k rows. It measures the Rust core, excluding
Qt/FFI, row projection, metadata conversion and rendering; it has no speed gate.
Run it optimized, with generated output on Aether:

```sh
CARGO_TARGET_DIR=/mnt/Aether/Desktop/GitHub/Orbit-build/apps/explorer/cargo-target \
TMPDIR=/mnt/Aether/Desktop/GitHub/Orbit-build \
cargo test --release --manifest-path apps/explorer/core/Cargo.toml --locked \
  directory_index::tests::lookup_benchmark -- --ignored --nocapture --test-threads=1
```
