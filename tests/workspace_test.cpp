#include <simplicity/workspace.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include "test_support.h"

int main() {
    using simplicity::Workspace;
    const auto nan = std::numeric_limits<double>::quiet_NaN();
    const auto inf = std::numeric_limits<double>::infinity();
    Workspace w;
    CHECK(w.tracks().size() == 4); CHECK(w.title() == "Late hours"); CHECK(!w.canUndo()); CHECK(!w.canRedo());
    CHECK(!w.undo()); CHECK(!w.redo()); CHECK(!w.clip(-1)); CHECK(!w.selectClip(-1));
    CHECK(!w.selectTrack(-1)); CHECK(!w.selectTrack(4));
    CHECK(!w.duplicateClip()); CHECK(!w.removeClip());
    CHECK(!w.setTitle("")); CHECK(!w.setTitle("   ")); CHECK(!w.setTitle(std::string(49, 'x'))); CHECK(!w.setTitle(w.title()));
    CHECK(w.setTitle("Test")); CHECK(w.title() == "Test"); CHECK(w.undo()); CHECK(w.redo());
    CHECK(!w.setBpm(nan)); CHECK(!w.setBpm(inf)); CHECK(!w.setBpm(39)); CHECK(!w.setBpm(241)); CHECK(!w.setBpm(120));
    CHECK(w.setBpm(40)); CHECK(w.setBpm(240)); CHECK(w.setBpm(120));
    CHECK(!w.renameTrack("")); CHECK(!w.renameTrack("Drums")); CHECK(w.renameTrack("Beat"));
    CHECK(!w.setLevel(nan)); CHECK(!w.setLevel(-61)); CHECK(!w.setLevel(7)); CHECK(!w.setLevel(-6));
    CHECK(w.setLevel(-60)); CHECK(w.setLevel(6)); CHECK(w.toggleMute()); CHECK(w.toggleMute()); CHECK(w.toggleSolo()); CHECK(w.toggleSolo());
    CHECK(w.tracks()[0].level == 6); CHECK(!w.tracks()[0].muted); CHECK(!w.tracks()[0].solo);
    CHECK(Workspace::snapped(nan, 1) == 0); CHECK(Workspace::snapped(1.2, 0) == 1.2); CHECK(Workspace::snapped(1.2, nan) == 1.2);
    CHECK(Workspace::snapped(1.2, -1) == 1.2); CHECK(Workspace::snapped(1.2, inf) == 1.2); CHECK(Workspace::snapped(1.2, 0.25) == 1.25);
    const int first = w.tracks()[0].clips[0].id;
    CHECK(w.selectClip(first)); CHECK(w.selectedTrack() == 0); CHECK(w.selectedClip() == first);
    // One movement API only: the old dead moveClip() was removed so callers cannot
    // pick between two disagreeing snapping/clamping contracts.
    CHECK(!w.moveClipTo(first, 0, nan)); CHECK(!w.moveClipTo(first, -1, 3)); CHECK(!w.moveClipTo(first, 99, 3));
    // A lane holds one clip per span. Demo lanes are packed 16 beats wide, so a same-lane
    // move must first have room; snapping and clamping still apply in that free space.
    CHECK(!w.moveClipTo(first, 0, 3.2)); CHECK(w.clip(first)->beat == 0); // Would enter clip 2.
    CHECK(w.resizeClip(first, 4)); CHECK(w.clip(first)->length == 4);      // Shrinking is always allowed.
    CHECK(w.moveClipTo(first, 0, 3.2)); CHECK(w.clip(first)->beat == 3);  // snapped(3.2, 1.0)
    CHECK(w.moveClipTo(first, 0, 0.6)); CHECK(w.clip(first)->beat == 1);  // snapped(0.6, 1.0)
    CHECK(w.moveClipTo(first, 0, -99)); CHECK(w.clip(first)->beat == 0);
    // Beat snapping means the last 4-beat-wide free slot is 60..63; 60 already holds the
    // lane's fourth clip, so the clamp lands on occupied ground and is refused.
    CHECK(!w.moveClipTo(first, 0, 1000)); CHECK(w.clip(first)->beat == 0);
    CHECK(w.resizeClip(first, 8)); CHECK(w.clip(first)->length == 8);  // 8..15 is free.
    CHECK(!w.resizeClip(first, 20)); CHECK(w.clip(first)->length == 8); // Would enter clip 2 at beat 16.
    CHECK(w.resizeClip(first, 4)); CHECK(w.clip(first)->length == 4);
    // A cross-lane move onto occupied space withdraws the clip underneath, never the
    // dragged one: the clip the user is moving always wins.
    const auto occupiedBy = w.tracks()[1].clips.front();
    CHECK(w.moveClipTo(first, 1, occupiedBy.beat));
    CHECK(w.clip(first) != nullptr); CHECK(w.clipLane(first) == 1); CHECK(w.clip(first)->beat == occupiedBy.beat);
    CHECK(w.clip(occupiedBy.id) == nullptr); // The old occupant was removed, not stacked under.
    CHECK(std::none_of(w.tracks()[1].clips.begin(), w.tracks()[1].clips.end(), [&](const auto& c) {
        return c.id != first && c.beat < w.clip(first)->beat + w.clip(first)->length
            && w.clip(first)->beat < c.beat + c.length; })); // No overlap anywhere in the lane.
    // Duplicate lands immediately after the source; the lane there is free (16..20),
    // so no falling back to a distant span is needed.
    CHECK(w.duplicateClip());
    CHECK(w.clip(w.selectedClip())->beat == 20); CHECK(w.clip(w.selectedClip())->length == 4);
    CHECK(w.removeClip()); CHECK(!w.removeClip());
    CHECK(w.selectClip(w.tracks()[3].clips[0].id)); CHECK(w.selectedTrack() == 3);
    // The toolbar adds at the playhead, but lane 3 is full, so it asks for the nearest
    // free span instead of stacking a fifth clip on top of the fourth.
    CHECK(w.seek(60)); CHECK(w.addClip());
    CHECK(w.clip(w.selectedClip())->length == 4);
    // It really did find free space (ignoring the clip it just created).
    CHECK(w.spanIsFree(3, w.clip(w.selectedClip())->beat, 4, w.selectedClip()));
    CHECK(w.clipCount(3) == 3); // One slot was retired by the cross-lane move above.
    CHECK(!w.seek(nan)); CHECK(w.seek(-1)); CHECK(w.position() == 0); CHECK(w.seek(100)); CHECK(w.position() == 64);
    w.advance(1); CHECK(w.position() == 64); // stopped
    w.togglePlay(); CHECK(w.playing()); CHECK(w.position() == 0);
    w.advance(0); w.advance(-1); w.advance(nan); w.advance(inf); CHECK(w.position() == 0);
    w.advance(0.5); CHECK(w.position() == 1); w.togglePlay(); CHECK(!w.playing());
    w.stop(); CHECK(w.position() == 0);
    CHECK(w.seek(63)); w.togglePlay(); w.advance(1); CHECK(w.position() == 1); CHECK(w.playing());
    w.loop = false; CHECK(w.seek(63)); w.advance(1); CHECK(w.position() == 64); CHECK(!w.playing());
    w.togglePlay(); CHECK(w.position() == 0); w.advance(1000000); CHECK(w.position() == 64); // bounded timer gap
    w.newSession(); CHECK(w.tracks().empty()); CHECK(w.selectedTrack() == -1); CHECK(w.selectedClip() == 0); CHECK(w.title() == "Untitled session");
    CHECK(!w.renameTrack("X")); CHECK(!w.removeTrack()); CHECK(!w.setLevel(0)); CHECK(!w.toggleMute()); CHECK(!w.toggleSolo()); CHECK(!w.addClip());
    CHECK(!w.addTrack("")); CHECK(!w.addTrack(" ")); CHECK(!w.addTrack(std::string(49, 'x')));
    CHECK(w.addTrack("New")); CHECK(w.selectedTrack() == 0); CHECK(w.addClip()); const int newClip = w.selectedClip();
    CHECK(w.selectTrack(0)); CHECK(w.selectedClip() == 0); CHECK(w.selectClip(newClip));
    // One clip per span means the 64-clip ceiling is reached with one-beat clips, not by
    // stacking: the 4-beat clip at 0 plus 60 ticks fills the 64-beat lane exactly.
    CHECK(w.addPattern("Tick", 1)); CHECK(w.selectPattern(w.activePattern()));
    for (int beat = 4; beat < 64; ++beat) CHECK(w.placePattern(0, beat));
    CHECK(w.clipCount(0) == 61); // 0..4 plus 60 one-beat ticks; the lane is exactly full.
    CHECK(!w.placePattern(0, 0)); CHECK(!w.paintPattern(0, {0, 32})); // Occupied spans are refused.
    CHECK(!w.addClip()); CHECK(!w.duplicateClip()); // No free span left in the lane.
    CHECK(w.removeTrack()); CHECK(w.tracks().empty()); CHECK(w.selectedTrack() == -1);
    CHECK(w.undo()); CHECK(w.tracks().size() == 1); CHECK(w.tracks()[0].clips.size() == 61); CHECK(w.redo());
    for (int i = 0; i < Workspace::maxTracks; ++i) CHECK(w.addTrack("Lane " + std::to_string(i)));
    CHECK(!w.addTrack("Overflow")); CHECK(w.selectTrack(0)); CHECK(w.removeTrack()); CHECK(w.selectedTrack() == 22);
    CHECK(w.undo()); CHECK(w.canRedo()); CHECK(w.setTitle("Branch history")); CHECK(!w.canRedo());
    // Undo history is bounded; repeated edits cannot retain an unbounded session graph.
    for (int i = 0; i < 100; ++i) CHECK(w.setTitle("Edit " + std::to_string(i)));
    int undos = 0; while (w.undo()) ++undos; CHECK(undos == 64);
    int redos = 0; while (w.redo()) ++redos; CHECK(redos == 64);
    w.resetDemo(); CHECK(w.tracks().size() == 4); CHECK(!w.playing()); CHECK(w.position() == 0); CHECK(w.selectedClip() == 0);
    CHECK(w.selectClip(w.tracks()[2].clips[1].id)); CHECK(w.clip(w.selectedClip())->length == 32);
}
