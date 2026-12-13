# Shell state contract

## Responsibility
JUCE-independent, in-memory workspace sketch state: track/clip selection, rename,
mute/solo/levels, add/delete/duplicate/move, grid snap, tempo, bounded undo/redo
and visual transport. This is not an audio graph or a persistence/session format.
Limits: 24 tracks, 64 clips/track, 16 bars of 4/4, tempo 40–240, level -60 to +6 dB,
48-byte names and 64 undo states. **A lane holds at most one clip at any instant**, and
clips reference actual note
sources; no audio buffers, devices or MIDI I/O exist.
Undo/redo history is bounded by depth **and** by approximate bytes
(`Workspace::maxUndoBytes`, 32 MiB): the oldest steps are discarded first, so a
session at the documented caps cannot retain unbounded snapshot memory. The newest
step is always kept so the last edit stays reversible.
Failed edits retain state, do not consume undo. Selection and transport are not
undo commands. Restoring an edit restores its selection; transport stays separate.

## Dependencies
C++ standard library only. No JUCE, engine, device, storage or SDK dependency.

## Threading
Single UI-thread owner. Allocates/copies bounded state on edits; never call from
an audio callback. advance is a visual wall-clock animation, not audio scheduling.
Stalls over 60 seconds are bounded; Stop resets position, loop wraps SONG’s 16 bars or
PAT’s active source. seek() clamps to the same transport length as loop/end handling,
so PAT never records a position past its source.

Continuous controls use a **gesture**: `beginGesture()` captures the pre-drag state,
`previewLevel()`/`previewPan()` update the live value without touching history, and
`endGesture()` records at most one undo step (and none if nothing changed). Gestures
never nest, and undo/redo cancel an in-flight gesture. Outside a gesture the preview
calls behave exactly like the undoable setters. In the GUI the fader and pan knob use
this API so one drag costs one undo step instead of consuming the whole budget.

## Tests
`tests/workspace_test.cpp`: valid/invalid/boundary edits, selection, snap, NaN/Inf,
loop/end behavior, pause/stop/seek, capacity, undo/redo and branching history.
`tests/pattern_test.cpp`: source/note validation and capacities, linked versus unique
edits, duration editing, paint atomicity, offset slicing, placements, pan and PAT
looping, with undo/redo.
`tests/state_invariants_test.cpp`: a fixed-seed randomized walk over the whole editing
API that re-checks every model invariant after each operation (unique ids, no dangling
source references, clips inside the workspace, valid selection, bounded history), plus
the history byte ceiling, PAT-vs-SONG seek clamping, paint selection, UTF-8-safe copy
names and one-undo-step fader/knob gestures.
All three run on Windows Debug/Release and under internal ASan/UBSan/coverage.

## Extension points
Future real session/command services should replace sketch state behind explicit
adapters, not make UI components audio-thread owners. No project save or stable
serialized format is promised. Do not interpret sketch levels as engine gain.

**One clip per span.** Every operation that puts a clip somewhere (`paintPattern`,
`placePattern`, `clonePlacement`, `moveClipTo`, `resizeClip`, `sliceClip`, `addClip`,
`duplicateClip`) resolves overlap rather than allowing it:

- placing, painting, cloning, growing or slicing into an occupied span is **refused**
  (a paint stroke skips an occupied step, so it stays idempotent in either direction);
- a **cross-lane move** onto an occupied span withdraws the clips it lands on — the clip
  being dragged always wins — so a drag never leaves a hidden clip underneath;
- `addClip`/`duplicateClip` (the toolbar paths) look for the nearest free span with
  `nearestFreeSpan()` and refuse when the lane is full.

This is why `spanIsFree()`/`clipLane()`/`clipCount()` are public: they are the vocabulary
the rule is expressed in, and the tests assert it through them. Consequences worth
knowing: the demo lanes are packed 16 beats wide, so placements must go where there is
room, and the 64-clips-per-lane ceiling is only reachable with short clips. The
randomized invariant test (`state_invariants_test`) checks the no-overlap rule after
every one of its 250 operations per session.

There is exactly one clip-movement API (`moveClipTo`). A second, untested `moveClip`
overload was removed because it disagreed with `moveClipTo` about snapping and
lane handling; do not reintroduce parallel mutators with different semantics.
Undo snapshots are whole-state copies; if sessions grow, replace them with a
command/delta log behind the same public API rather than widening the byte ceiling.

## Pattern editing milestone
Pattern sources (max 128) contain up to 512 integer-tick notes (96 ticks/beat,
1–64 beat source length, four stable MIDI channel slots, pitch 0–127, velocity
1–127). Clips reference stable pattern IDs and may repeat the source. Borrowed
pointers/references expire on edits/undo/redo. Source creation, linked edits,
unique copies, in-use deletion rejection, placement/paint, trim/slice and note
editing run on the single UI owner; all mutation is bounded and undoable. No
sound, plugin identity, serialization or audio routing is claimed.
