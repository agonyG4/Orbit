# Orbit

Orbit is the AstreaOS native applications repository. The current production
application is the Qt 6/C++ Explorer with Rust components for filesystem
backend work, launching, and the file chooser portal.

The `old/` directory contains preserved legacy application source. It is an
archive boundary, not part of the active build. `Bench/` and the former
`Apps/Explorer/native` migration layout are retired.

## Build

Prerequisites are Qt 6.11+, a C++17 compiler, CMake 3.23+, Rust/Cargo, and a
session D-Bus implementation for the portal test, plus the installed Eclipse
`AstreaSDK::Core` package (including shared file icons).

Point CMake at the SDK installation using `CMAKE_PREFIX_PATH`. For local
normal development, keep both build trees and the SDK staging prefix on Aether:

```sh
export TMPDIR=/mnt/Aether/Desktop/GitHub/tmp
export XDG_CACHE_HOME=/mnt/Aether/Desktop/GitHub/cache
export CARGO_TARGET_DIR=/mnt/Aether/Desktop/GitHub/Orbit-build/apps/explorer/cargo-target
cmake -S /home/agony/GitHub/Orbit -B /mnt/Aether/Desktop/GitHub/Orbit-build \
  -DCMAKE_PREFIX_PATH=/mnt/Aether/Desktop/GitHub/Eclipse-build/sdk-runtime-prefix
cmake --build /mnt/Aether/Desktop/GitHub/Orbit-build
```

The SDK can be staged there with Eclipse's `cmake --install` using
`--component AstreaSDK --prefix` and that prefix. Orbit uses package discovery;
it does not embed Eclipse source paths. Installed Explorer requires the SDK
shared library to be discoverable by the platform loader. For a nonstandard
staging prefix, configure an install RPATH or use `LD_LIBRARY_PATH` when testing.
The CMake build automatically records the discovered library's build RPATH.
The Explorer core also links the system PCRE2 16-bit library for file chooser filters.

```sh
cmake --preset debug
cmake --build --preset debug
ctest --preset debug --output-on-failure
```

Release uses the corresponding `release` configure, build, and test presets.
The canonical Rust check is:

```sh
cargo test --workspace --locked
```

## Tests and qualification

Run the Python/QML checks with:

```sh
python3 -m unittest discover -s apps/explorer/tests/qml -p 'test*.py'
python3 -m unittest discover -s shared/qml/Astrea/I18n -p 'test*.py'
python3 shared/qml/Astrea/I18n/validate_i18n.py
python3 scripts/verify_orbit_source_gate.py
python3 scripts/verify_explorer_clean_install.py
```

The clean-install check builds from the repository root into an isolated
prefix, clears runtime environment overrides, and smoke-tests normal and
portal Explorer startup.

The shared Components NotificationClient contract test has a pre-existing
`astrea-notify` contract mismatch; it is tracked separately from this
structural-reset qualification and is not changed here.

## Repository shape

Production ownership is explicit:

```text
apps/explorer/       Explorer QML, C++, Rust backend, and tests
shared/qml/Astrea/   Astrea.Components, Astrea.Files, Astrea.I18n modules
services/            launch, file chooser portal, and session integration
scripts/             permanent source and clean-install gates
docs/                repository architecture, build, and test guidance
old/                 legacy source archive
```

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md), [docs/BUILDING.md](docs/BUILDING.md),
and [docs/TESTING.md](docs/TESTING.md) for the living repository contract.
