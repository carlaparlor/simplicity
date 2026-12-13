# Review fixes: bounded history, verified gates, paint and drop contracts — 2026-12-13

## Request / bounded scope

Act on a full review of the repository: fix the concrete bugs, risky code, missing
tests, documentation gaps and developer-experience problems it listed. No feature work,
no new dependency, no platform or product-scope change. Every fix keeps the existing
honest-boundary rules: no audio, no saving, no fabricated capability.

## Implementation

**Shell (`modules/shell`)**

- Undo/redo history is now bounded by approximate memory (`maxUndoBytes`, 32 MiB) as
  well as by depth (64). Oldest steps are discarded first; the newest step is always
  retained, so the last edit stays reversible. `historyBytes()` exposes the retained
  size so tests can assert the ceiling.
- Continuous controls get explicit gestures: `beginGesture()`/`endGesture()` with
  `previewLevel()`/`previewPan()`. One fader or knob drag is one undo step (or none if
  the value did not change), and undo/redo cancel an in-flight gesture.
- `seek()` clamps to `transportLength()` instead of the 16-bar song length, so PAT mode
  can no longer hold a position past its source and snap back on play. A single
  `transportLength()` definition now lives beside the transport code.
- Removed the dead, untested `moveClip()` overload that disagreed with `moveClipTo()`
  about snapping and lanes. `moveClipTo()` is the only movement API.
- `paintPattern()` now reports the id of the clip it actually created instead of
  `nextId - 1`, which could name a clip that was never pushed.
- Clone/make-unique suffix names by truncating whole UTF-8 codepoints, so copied names
  stay within `maxNameBytes` (48) and remain valid UTF-8. One limit now covers tracks
  and sources.
- `addClip()` performs every state change (including implicit pattern creation) inside
  the recorded undo step.

**GUI (`modules/gui`)**

- Paint repeats the active source in both drag directions from a fixed anchor; a
  right-to-left stroke previously painted nothing or a stale span.
- The pattern drop handler validates the description prefix, the source id, the lane
  and the placement result before mutating, and ignores out-of-range drops instead of
  silently no-oping.
- The drag description `"pattern:<id>"` and the interactive component ids are single
  public constants on `WorkspaceView`; `PatternPanel` and the playlist target use them.
- New public test surface: `interactiveControlIds()` and `runPlaylistContractTest()`
  (paint both directions, accepted/rejected drops, one-undo-step fader drag).
  `interactiveControlIds()` returns every named component, not only buttons; the
  playlist and both zoom grips are plain components, and the first CI run of the GUI
  test failed with `Missing control id: time-zoom-bar` until the collector was fixed.
- Fader and pan now use the shell gesture API.

**Policy (`tools/check_architecture.py`, ADR 0007)**

- A registered test must own a real `add_executable` for that source and that target
  must be reached by `add_test` (directly or via `foreach`); CMake comments no longer
  count as wiring.
- Every test target named in `README.md` or `docs/**/*.md` must be registered in
  `tests/CMakeLists.txt` or `app/CMakeLists.txt`.
- `docs/workflow.md` and `README.md` must keep the branch-protection limitation
  disclosure, so the repository cannot read as protected when it is not.

**Documentation**

- Removed the non-existent `juce_bootstrap` suite from `docs/testing.md` and
  `docs/modules/juce_adapter.md`.
- `docs/windows-setup.md` no longer lists a removed inspector and describes the actual
  menu-bar/patterns/dock layout.
- Added `CONTRIBUTING.md` (build, change record rules, adding a module, house rules),
  `.editorconfig` (UTF-8/LF, matching the `-utf-8` build and byte-compared assets) and a
  broader `.gitignore` (VS, `build-*`, `build-policy`, editor/OS noise).
- Shell, GUI and testing contracts document the new behaviour.

**App (`app`)**

- `--smoke-test` accepts `--report=<path>` as well as `--report <path>`, instead of
  silently failing with exit 2 when the order differs.

## Verification (actual results)

Run in this Linux analysis environment; the Windows GUI/installer gates must be
confirmed by CI on the PR head.

- `python3 tools/check_architecture.py` — **passed**.
- `python3 -m unittest discover -s tests -p 'test_*.py'` — **66 passed**
  (63 before; +3 new mutation tests, +1 fixture fix for `README.md`).
- `workspace_test`, `pattern_test`, `state_invariants_test` built with
  `-Wall -Wextra -Wpedantic -Werror` and run — **all passed**.
- The same three under `-fsanitize=address,undefined` with
  `ASAN_OPTIONS=detect_leaks=1` — **all passed**.
- `state_invariants_test` walks 120 fixed-seed sessions × 250 random operations and
  re-checks every model invariant after each call; it also asserts the history byte
  ceiling, PAT/SONG seek clamping, paint selection, UTF-8-safe copy names and gesture
  accounting.

## Known limitations / not verified here

- The GUI, JUCE adapter and Windows application were **not compiled** in this
  environment (no JUCE/MSVC toolchain). `gui_controls_and_render` (from `tests/gui_test.cpp`),
  `gui_application`, sanitizer/coverage and installer gates must pass on the PR head;
  do not treat this record as evidence for them.
- The byte bound is an approximation of owned capacity, not a heap profiler. Whole-state
  snapshots remain; a command/delta log is the follow-up (see ADR 0007).
- Branch protection is still **not applied server-side**; only the disclosure is now
  enforced. An owner must apply `.github/branch-protection.json` with an integration
  that has branch-administration permission.
- Manual acceptance still needed: paint feel, drag-and-drop with the real mouse,
  fader gesture feel, DPI/screen-reader behaviour.
