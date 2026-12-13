# Playlist: one clip per span, honest clicks and grab-relative drags — 2026-12-13

## Request / bounded scope

The playlist "feels iffy". Fix the whole list of objective defects in it — stacking,
imprecise dragging, clicks that create things, zoom/scroll drifting — keeping the
existing look, adding tests for each. No new feature, dependency or platform change; the
product stays an editing shell with no audio, import or saving.

## Implementation

**Shell model (`modules/shell`) — overlap is now impossible, not just unlikely**

The renderer and hit-testing assume one clip at a position. Nothing enforced that, so
clips could stack, the top one hid the one underneath, and clicks resolved to whichever
happened to come first. The rule is now stated once and enforced everywhere:

- **A lane holds at most one clip at any instant.** `paintPattern`, `placePattern`,
  `clonePlacement`, `resizeClip` (when growing) and `sliceClip` (right-hand piece) are
  **refused** when the span is occupied; `paintPattern` skips an occupied step so a
  stroke stays idempotent in either drag direction.
- `moveClipTo` across lanes **withdraws** the clips it lands on — the dragged clip always
  wins — so the result is predictable and never leaves a hidden clip. A same-lane move
  into a neighbour is refused.
- `addClip`/`duplicateClip` (the toolbar paths) use the new `nearestFreeSpan()` to find
  free space instead of stacking on the playhead, and refuse when the lane is full.
- New public queries `spanIsFree()`, `clipLane()`, `nearestFreeSpan()`, `clipCount()`:
  the vocabulary the rule is written in, so tests assert it rather than mirror internals.
- Fixed in passing: the same-lane move treated a clip as its own blocker when the source
  and destination lane were the same, and `resizeClip`'s growth check counted the clip
  being resized as a neighbour.

**GUI (`modules/gui`)**

- **Drags are grab-relative.** The clip keeps its offset under the cursor; previously the
  clip's left edge snapped to the pointer, so a grab at the right end of a clip jumped it
  by up to its own length on the first pixel of movement.
- **Trimming is an explicit 6 px edge.** The body always moves; the right edge trims and
  the cursor becomes `LeftRightResizeCursor` there, measured against the clip's committed
  bounds so the zone cannot slide away mid-drag. Hovering shows the handle.
- **Paint mode no longer swallows clip drags.** A stroke is armed on mouse-down but only
  becomes an edit after 4 px of movement, so a click in Draw/Paint selects the lane and
  creates nothing (previously any click in Draw mode placed a clip, and any drag in Paint
  mode painted instead of moving the clip).
- Hit targets are the drawn clip grown 2 px horizontally, so 1-beat clips are clickable;
  the hovered clip is outlined.
- Ctrl+wheel zoom anchors on the beat under the cursor (it used a normalised value that
  ignored the scroll position), so zooming into a later bar no longer jumps to the start.
- The playhead is a bright 1 px core over a dark 1 px shadow: a single 1 px `ink` line was
  invisible where it crossed a clip's own contrast tick marks.

**Tests**

- `state_invariants_test`: the no-overlap rule is now part of `consistent()`, so it is
  checked after **every** one of the 120 sessions × 250 random operations, and a new
  `aLaneNeverHoldsTwoClipsAtOnce()` walks every entry point (place, paint, clone, move,
  resize, toolbar add/duplicate).
- `workspace_test`: same-lane vs cross-lane move semantics, growth into free space vs into
  a neighbour, the toolbar's nearest-free-span behaviour, and the 64-clip ceiling reached
  honestly with 1-beat clips.
- `pattern_test`: slice refused at both clip edges, paint refused on an occupied span and
  accepted in a real gap, cross-lane arrival retiring the occupant.
- `runPlaylistContractTest` (CI-only, GUI): a click creates nothing in Draw/Paint, a drop
  on an occupied span is refused, a Paint-mode drag moves the clip grab-relatively as one
  undo step, and a drag onto an occupied span leaves the clip untouched.

**Documentation**

- `docs/modules/shell.md`: the one-clip-per-span rule, what each operation does about
  overlap, and the consequences (packed demo lanes, 64-clip ceiling needs short clips).
- `docs/modules/gui.md`: grab-relative drags, the explicit trim edge, the 4 px stroke
  threshold, hit padding, hover feedback, zoom anchoring and the playhead.
- `docs/gui-shell.md`: the user-facing editing description matches.

## Verification (actual results)

Run here on Linux; the GUI itself cannot be compiled in this environment (no JUCE toolchain).

- `python3 tools/check_architecture.py` — **passed**.
- `workspace_test`, `pattern_test`, `state_invariants_test` built with
  `-Wall -Wextra -Wpedantic -Werror` and run — **all passed**.
- The same three under `-fsanitize=address,undefined` with
  `ASAN_OPTIONS=detect_leaks=1` — **all passed**.
- `state_invariants_test` passes with the overlap invariant asserted after each of its
  30 000 operations.
- The new `runPlaylistContractTest` scenarios were replayed against the model alone in a
  scratch harness (mouse geometry reproduced as model calls): occupied-span drop refused,
  grab-relative move by the drag distance, one undo step, refused drag leaves the clip in
  its lane.

## Known limitations / not verified here

- **The GUI was not compiled here.** `gui_controls_and_render` (`tests/gui_test.cpp` +
  `runPlaylistContractTest`) and the Windows application must pass on the PR head; this
  record is not evidence for them. Everything above about cursors, hover and rendering is
  read-verified code plus model-level tests, not something I executed.
- Manual acceptance still needed: drag feel, trim-edge precision with a real mouse,
  picking up 1-beat clips, and whether the playhead reads clearly over every clip colour.
- Clips still cannot be dragged past the workspace end, and there is no ripple/linked
  trimming — out of scope here.
- Very long patterns (64 beats) simply cannot fit in a lane that already holds clips; they
  are refused rather than pushed somewhere else, which is honest but may feel restrictive
  with the packed demo lanes.
