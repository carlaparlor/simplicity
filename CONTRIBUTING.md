# Contributing to Simplicity

Simplicity is a **Windows 10/11 x64 only** C++20 / JUCE desktop application. It is
currently an in-memory editing shell: no audio output, recording, import or project
saving. Please keep it honest — never present planned work as working functionality.

`AGENTS.md` is the binding engineering agreement. This page is the human-sized
summary of what you need to know before your first pull request.

## Build and test

Requirements: Visual Studio 2022 C++ tools, CMake >= 3.25, Python >= 3.11, Git.

```bat
setup.cmd -NoInstall                       :: configure, build Release, run all tests
setup.cmd -NoInstall -Configuration Debug  :: same in Debug
setup.cmd                                  :: additionally installs missing tools via winget
```

The entry point never changes your PowerShell execution policy. On Linux/macOS the
default CMake configuration is rejected on purpose; the internal analysis presets
(`SIMPLICITY_ANALYSIS_ONLY=ON`) exist only for sanitizer and coverage jobs and are
not supported product targets. See [Testing](docs/testing.md) for every gate and its
exact command.

## What a change needs

1. **Scope** — say what changes and, just as importantly, what does not.
2. **Code** — stay inside the module that owns the behaviour. The dependency graph
   lives in `architecture/modules.json`; the build rejects undeclared includes,
   cycles, JUCE leaking into domain modules and non-canonical module `CMakeLists.txt`.
3. **Tests** — positive, negative, boundary and regression coverage for every
   behaviour change. `CHECK` from `tests/test_support.h`, never `assert`.
4. **Docs** — update the module contract in `docs/modules/<module>.md` and add a
   record under `docs/changes/`.
5. **PR** — open it against `main`, wait for the **Required gates** check, then merge
   that explicit PR. Never force-push, never push to `main` directly.

The change-evidence gate enforces points 2-4 mechanically:

```sh
python3 tools/check_architecture.py --base origin/main
```

## Change records

`docs/changes/NNNN-slug.md` records what was requested, what was implemented, the
actual test results and the remaining limitations. Numbers are sequential; gaps mean
a record was reverted or superseded (for example `0008` was reverted by
[0009](docs/changes/0009-revert-workspace-chrome.md)). Never reuse a number and never
edit a merged record's claimed results — add a new record instead.

## Architecture policy changes

Changing `architecture/modules.json`, `tools/check_architecture.py`, the root
`CMakeLists.txt`, `CMakePresets.json`, the CI workflow, the branch-protection payload
or `cmake/*.cmake` requires an **ADR** in `docs/adr/` plus updated mutation tests in
`tests/test_architecture.py` in the same PR. The gate will tell you if one is missing.

Adding a module end to end:

1. Add it to `architecture/modules.json` with its `dependencies`, `external` (only
   `core`/`sdk` may be dependency-free, and only `juce_adapter`/`gui` may take an
   approved JUCE family) and its `tests` list.
2. Run `python3 tools/check_architecture.py` — on a missing or stale module CMake it
   prints the exact canonical `CMakeLists.txt` to write. Paste it verbatim.
3. Write `docs/modules/<module>.md` with the required sections: `## Responsibility`,
   `## Dependencies`, `## Threading`, `## Tests`, `## Extension points`.
4. Register each test file with a real `add_executable`/`add_test` pair in
   `tests/CMakeLists.txt` and add the source under `modules/<module>/src`.

## House rules worth repeating

- **Keep the real-time contract.** No allocation, locking, I/O, logging or throwing in
  anything reachable from a processing callback. Prepare outside the callback.
- **Do not fake capability.** Disabled or unavailable features must say so in the UI
  and in the docs; no animated meters or invented library content.
- **Bounded state.** Every editing operation is capacity-limited and undoable; invalid
  or no-op operations must not consume an undo step.
- **No architecture bypass to get tests green.** Change policy deliberately, with an
  ADR and tests, or do not change it.
- **Licensing is unresolved.** JUCE, the bundled RetroByte font and the application
  icon are not cleared for public distribution. Do not publish releases.

## Reporting a problem

Use the "Bug or post-merge feedback" issue template: merged PR, OS/compiler, exact
steps, expected vs actual behaviour with logs (remove secrets).
