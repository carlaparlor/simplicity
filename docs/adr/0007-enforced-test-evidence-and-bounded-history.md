# ADR 0007: Enforce test evidence, honest gate claims and bounded undo memory

- Status: accepted
- Date: 2026-12-13
- Extends ADR 0001/0002 (policy mechanism and delivery contracts); no dependency
  edge, platform or product-scope change.

## Context

A review of the repository found that several checks and documents asserted more than
the build actually enforced:

1. `tools/check_architecture.py` accepted a test filename appearing *anywhere* in
   `tests/CMakeLists.txt`, including inside a CMake comment or in another target's
   argument list. A manifest entry plus an unused source file therefore looked wired.
2. `docs/testing.md` and `docs/modules/juce_adapter.md` named a `juce_bootstrap`
   suite that does not exist. The documentation claimed a gate that never ran, which
   `AGENTS.md` explicitly forbids.
3. `.github/branch-protection.json` is a *request payload*, and `docs/workflow.md`
   honestly records that it was never applied (the integration returns 403). Nothing
   stopped a future edit from deleting that disclosure while the checker kept
   passing, so the repository could read as protected when it was not.
4. `Workspace` snapshotted the entire session (all tracks, sources and notes) for
   every undoable edit and kept 64 of them. Depth was bounded, memory was not: at the
   documented caps one snapshot is tens of megabytes, so the ceiling was unbounded in
   practice. A fader drag also recorded one step per value change, burning the whole
   history budget in a single gesture.
5. Two public mutators (`moveClip`, `moveClipTo`) implemented different movement
   contracts; only `moveClipTo` was used. Clone/make-unique truncated names at a raw
   byte offset, which could emit invalid UTF-8.

## Decision

- **Test wiring is verified mechanically.** A registered test must own a real
  `add_executable(...)` target for that exact source, and that target must be reached
  by an `add_test(...)` command (directly or through a `foreach` list). CMake `#`
  comments are stripped before matching.
- **Documented tests must exist.** Every `*_test` / `*_controls_and_render` /
  `*_application` target named in `README.md` or `docs/**/*.md` must be registered in
  `tests/CMakeLists.txt` or `app/CMakeLists.txt`. Naming a suite in prose is now a
  build error, so drift is caught at configure time.
- **The protection limitation is part of the contract.** `docs/workflow.md` must keep
  the "not verified/enabled by this implementation" disclosure and `README.md` must
  keep pointing at the permission limitation. The payload file remains an intent
  artifact; the checker still validates its shape but no longer implies enforcement.
- **Undo history is bounded by bytes as well as depth** (`maxUndoBytes`, 32 MiB),
  dropping oldest steps first and always keeping the newest. Continuous controls use
  explicit gestures, so one drag is one undo step.
- **One mutator per behaviour.** `moveClip` is removed; `moveClipTo` is the only clip
  movement API. Name suffixing truncates whole UTF-8 codepoints
  (`Workspace::maxNameBytes` shared by tracks and sources).

## Consequences and alternatives

The checker remains lexical, not a CMake interpreter: it verifies that a target and
its test-registration line exist, not that the test passes. That is still a strictly stronger
claim than a filename match, and the mutation tests in `tests/test_architecture.py`
pin each new rule (comment-only wiring, foreign-target ownership, undocumented target,
removed disclosure).

The byte bound is an approximation of owned capacity, not a heap profiler, and it does
not make snapshots cheap: a session at the caps still holds tens of megabytes of live
state. Replacing whole-state snapshots with a command/delta log is the real fix and
belongs in a future session/persistence module, behind the same public API.

A simpler alternative — generating `tests/CMakeLists.txt` from
`architecture/modules.json` — was rejected for now because the existing file mixes a
shared compile loop with per-target timeout properties. Deriving it is worth doing
when the number of custom properties grows, but it is a larger change than the defect
warrants today.
