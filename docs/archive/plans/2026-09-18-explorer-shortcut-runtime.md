# Astrea Explorer Shortcut Runtime Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Synchronize the existing AstreaNative installation with the rebuilt Explorer so the current Super+E shortcut launches that build.

**Architecture:** Keep the Hyprland binding, desktop entry, and root-aware launcher unchanged. Reuse the repository's CMake install rules to update the already-selected `/home/agony/.local/share/AstreaNative` prefix with the debug executable and matching QML/runtime artifacts.

**Tech Stack:** CMake 3.23+, Qt 6.11+, Rust/Cargo, CTest, Hyprland Lua configuration, Astrea native runtime.

## Global Constraints

- Compile in the existing repository build tree; do not create a temporary or alternate build tree.
- Use the existing `build/debug` preset and install prefix `/home/agony/.local/share/AstreaNative`.
- Do not change the Hyprland shortcut or launcher flow unless verification proves the existing flow cannot resolve the installed build.
- Do not use subagents.
- Commit repository changes when source or documentation files change; the runtime install itself is outside Git.

---

### Task 1: Rebuild and synchronize the selected native runtime

**Files:**
- Build output: `build/debug/astrea-explorer`
- Installed runtime: `/home/agony/.local/share/AstreaNative/bin/astrea-explorer` and `/home/agony/.local/share/AstreaNative/share/Astrea`

**Interfaces:**
- Consumes: existing CMake preset `debug` and the install rules in `apps/explorer/CMakeLists.txt`.
- Produces: a native executable and runtime tree selected by `bin/astrea-explorer-open`.

- [x] **Step 1: Rebuild the in-place debug tree**

Run:

```sh
cmake --build --preset debug
```

Expected: exit status 0 and target `astrea-explorer` built under
`build/debug`.

- [x] **Step 2: Install the rebuilt target into the existing native prefix**

Run:

```sh
cmake --install build/debug --prefix /home/agony/.local/share/AstreaNative
```

Expected: the executable and Explorer runtime files are updated under
`/home/agony/.local/share/AstreaNative`.

- [x] **Step 3: Verify the shortcut's resolved binary**

Run:

```sh
readelf -n build/debug/astrea-explorer | rg 'Build ID'
readelf -n /home/agony/.local/share/AstreaNative/bin/astrea-explorer | rg 'Build ID'
sha256sum build/debug/apps/explorer/runtime/Astrea/Apps/Explorer/Main.qml /home/agony/.local/share/AstreaNative/share/Astrea/Apps/Explorer/Main.qml
```

Expected: both binaries report the same ELF build ID and both QML files report
the same SHA-256 digest. The installed ELF may have a different raw hash
because CMake rewrites its RUNPATH during installation.

### Task 2: Verify behavior and repository state

**Files:**
- Test artifacts: `build/debug`
- Repository state: Git worktree only; no source file changes expected.

**Interfaces:**
- Consumes: the synchronized native runtime from Task 1.
- Produces: fresh test evidence and a clean repository state.

- [x] **Step 1: Run the complete debug test preset**

Run:

```sh
ctest --preset debug --output-on-failure
```

Expected: exit status 0 with all registered tests passing.

- [x] **Step 2: Confirm Git state**

Run:

```sh
git status --short --branch
```

Expected: no uncommitted repository changes. Do not create an empty commit;
the runtime synchronization is outside the repository.
