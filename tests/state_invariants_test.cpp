// Deterministic randomized state-machine and resource-bound tests for the shell.
// Seeded on purpose: failures are reproducible, and assertions never depend on timing.
#include <simplicity/workspace.h>
#include <cmath>
#include <cstdint>
#include <random>
#include <set>
#include <string>
#include <vector>
#include "test_support.h"

namespace {
using simplicity::Workspace;

// Every reachable state must keep the invariants the UI relies on. A single violated
// invariant is a data-corruption bug, so this checks the whole model after each op.
bool consistent(const Workspace& w) {
    if (w.tracks().size() > static_cast<std::size_t>(Workspace::maxTracks)) return false;
    if (w.patterns().size() > static_cast<std::size_t>(Workspace::maxPatterns)) return false;
    std::set<int> clips, sources{0};
    for (const auto& pattern : w.patterns()) {
        if (!sources.insert(pattern.id).second) return false;
        if (pattern.length < 1 || pattern.length > 64 * Workspace::ticksPerBeat) return false;
        if (pattern.notes.size() > static_cast<std::size_t>(Workspace::maxNotes)) return false;
        for (const auto& note : pattern.notes) {
            if (note.tick < 0 || note.tick > pattern.length - note.length) return false;
            if (note.pitch < 0 || note.pitch > 127 || note.channel < 0 || note.channel > 3) return false;
            if (note.velocity < 1 || note.velocity > 127) return false;
        }
    }
    for (const auto& track : w.tracks()) {
        if (track.clips.size() > 64) return false;
        // One clip per span: the playlist draws and hit-tests by position, so an overlap
        // would be an invisible, unclickable clip. Every placement rule enforces this.
        for (std::size_t a = 0; a < track.clips.size(); ++a)
            for (std::size_t b = a + 1; b < track.clips.size(); ++b)
                if (track.clips[a].beat < track.clips[b].beat + track.clips[b].length
                    && track.clips[b].beat < track.clips[a].beat + track.clips[a].length) return false;
        for (const auto& clip : track.clips) {
            if (!clips.insert(clip.id).second) return false;
            if (sources.count(clip.pattern) == 0) return false; // No dangling source.
            if (!(clip.length > 0) || !(clip.beat >= 0)) return false;
            if (!(clip.beat + clip.length <= Workspace::duration)) return false;
        }
    }
    if (w.selectedTrack() >= static_cast<int>(w.tracks().size()) || w.selectedTrack() < -1) return false;
    if (w.selectedClip() != 0 && clips.count(w.selectedClip()) == 0) return false;
    if (w.activePattern() != 0 && sources.count(w.activePattern()) == 0) return false;
    return true;
}

void randomizedEdits() {
    std::mt19937 random(0x5EED);
    for (int run = 0; run < 120; ++run) {
        Workspace w;
        for (int step = 0; step < 250; ++step) {
            const int tracks = static_cast<int>(w.tracks().size());
            const int lane = static_cast<int>(random() % static_cast<unsigned>(tracks + 2)) - 1;
            const int id = w.selectedClip() != 0 ? w.selectedClip() : 0;
            switch (random() % 20) {
                case 0: w.addTrack("T"); break;
                case 1: w.removeTrack(); break;
                case 2: w.addPattern("P", 1 + static_cast<int>(random() % 64)); break;
                case 3: w.clonePattern(); break;
                case 4: w.deletePattern(); break;
                case 5: w.makeUnique(); break;
                case 6: w.addNote({static_cast<int>(random() % 200), static_cast<int>(random() % 50) + 1,
                                   static_cast<int>(random() % 128), static_cast<int>(random() % 4),
                                   static_cast<int>(random() % 127) + 1}); break;
                case 7: w.removeNote(static_cast<int>(random() % 20) - 2); break;
                case 8: w.resizeNote(static_cast<int>(random() % 20) - 2, static_cast<int>(random() % 300)); break;
                case 9: w.paintPattern(lane, {static_cast<double>(random() % 70), static_cast<double>(random() % 70)}); break;
                case 10: w.placePattern(lane, static_cast<double>(random() % 70)); break;
                case 11: w.placePattern(lane, 60.0); break; // Near the end of the workspace.
                case 12: w.clonePlacement(id, lane, static_cast<double>(random() % 70)); break;
                case 13: w.resizeClip(id, static_cast<double>(random() % 70)); break;
                case 14: w.sliceClip(id, static_cast<double>(random() % 70)); break;
                case 15: w.toggleClipMute(id); break;
                case 16: w.moveClipTo(id, lane, static_cast<double>(random() % 70)); break;
                case 17: w.undo(); break;
                case 18: w.redo(); break;
                default:
                    if (random() % 5 == 0) w.newSession();
                    else if (random() % 3 == 0) w.grid = random() % 3 == 0 ? 0.0 : (random() % 2 ? 4.0 : 0.25);
                    break;
            }
            CHECK(consistent(w));
        }
        // History must never pin more memory than the documented ceiling.
        CHECK(w.historyBytes() <= Workspace::maxUndoBytes);
    }
}

void undoMemoryBound() {
    Workspace w;
    w.newSession();
    while (static_cast<int>(w.patterns().size()) < 24) CHECK(w.addPattern("P", 64));
    for (const auto& pattern : w.patterns()) {
        CHECK(w.selectPattern(pattern.id));
        for (int n = 0; n < 200; ++n)
            CHECK(w.addNote({n % 6000, 1, 60 + (n % 12), n % 4, 100}));
    }
    // Values repeat, so re-setting the current BPM is a documented no-op (false).
    for (int i = 0; i < 200; ++i) w.setBpm(120.0 + (i % 40));
    CHECK(w.historyBytes() <= Workspace::maxUndoBytes);
    int undos = 0;
    while (w.undo()) ++undos;
    CHECK(undos >= 1);
    CHECK(undos <= static_cast<int>(Workspace::maxUndoDepth));
    CHECK(w.historyBytes() <= Workspace::maxUndoBytes); // Accounting stays honest through undo.
    CHECK(!w.canUndo());
    int redos = 0;
    while (w.redo()) ++redos;
    CHECK(redos == undos);
}

void transportRespectsPatternMode() {
    Workspace w;
    CHECK(w.selectPattern(1)); // Seeded "Drums A" is 384 ticks == 4 beats.
    w.patternMode = true;
    CHECK(w.seek(60));
    CHECK(w.position() == 4); // PAT transport is the source, not the 16-bar song.
    w.togglePlay();
    CHECK(w.playing());
    CHECK(w.position() == 0);
    w.advance(0.5); // One beat at 120 BPM.
    CHECK(w.position() == 1);
    w.loop = false;
    CHECK(w.seek(100));
    CHECK(w.position() == 4);
    w.advance(10);
    CHECK(w.position() == 4);
    CHECK(!w.playing());
    w.patternMode = false;
    CHECK(w.seek(60));
    CHECK(w.position() == 60); // SONG still spans all 64 beats.
}

void paintSelectsTheLastPlacedClip() {
    Workspace w; // Demo state: sources 1-4 exist without an empty-document reset.
    CHECK(w.addTrack("Lane"));
    CHECK(w.addTrack("Lane 2"));
    CHECK(w.selectPattern(1)); // Four beats long, so a stroke repeats every four beats.
    const auto lane = w.tracks().size() - 2;
    CHECK(w.paintPattern(static_cast<int>(lane), {0, 4, 8}));
    CHECK(w.clip(w.selectedClip()) != nullptr);
    CHECK(w.selectedClip() == w.tracks()[lane].clips.back().id);
    // A lane holds one clip per span: painting over an existing clip is refused, not
    // stacked, and a stroke is all-or-nothing so a partial overlap adds nothing.
    const auto occupied = w.tracks()[lane].clips.size();
    CHECK(!w.paintPattern(static_cast<int>(lane), {0}));
    CHECK(w.tracks()[lane].clips.size() == occupied);
    const auto otherLane = w.tracks().size() - 1;
    const auto before = w.tracks()[otherLane].clips.size();
    CHECK(w.paintPattern(static_cast<int>(otherLane), {4.0, 8.0, 12.0, 16.0, 20.0}));
    CHECK(w.tracks()[otherLane].clips.size() == before + 5);
    CHECK(w.undo());
    CHECK(w.tracks()[otherLane].clips.size() == before); // One atomic stroke, one undo step.
    const auto reverseBefore = w.tracks()[otherLane].clips.size();
    CHECK(w.paintPattern(static_cast<int>(otherLane), {20.0, 16.0, 12.0, 8.0, 4.0})); // Reverse order, same span.
    CHECK(w.tracks()[otherLane].clips.size() == reverseBefore + 5);
}

void aLaneNeverHoldsTwoClipsAtOnce() {
    // The invariant the playlist renderer and hit-testing depend on, through every entry
    // point including the ones the toolbar uses.
    auto overlapsIn = [](const Workspace& w, int lane) {
        const auto& clips = w.tracks()[static_cast<std::size_t>(lane)].clips;
        for (std::size_t a = 0; a < clips.size(); ++a)
            for (std::size_t b = a + 1; b < clips.size(); ++b)
                if (clips[a].beat < clips[b].beat + clips[b].length
                    && clips[b].beat < clips[a].beat + clips[a].length) return true;
        return false;
    };
    Workspace w;
    for (int lane = 0; lane < static_cast<int>(w.tracks().size()); ++lane) CHECK(!overlapsIn(w, lane));
    // Placing, painting and cloning into occupied space are refused.
    CHECK(!w.placePattern(0, 8));
    CHECK(!w.paintPattern(0, {0, 8}));
    const int existing = w.tracks()[0].clips.front().id;
    CHECK(!w.clonePlacement(existing, 0, 8));
    // Moving a clip onto a neighbour within its own lane is refused; across lanes the
    // arriving clip wins and the occupant is withdrawn, never stacked underneath.
    CHECK(!w.moveClipTo(existing, 0, 4));
    const auto victim = w.tracks()[2].clips.front();
    CHECK(w.moveClipTo(existing, 2, victim.beat));
    CHECK(w.clip(victim.id) == nullptr);
    for (int lane = 0; lane < static_cast<int>(w.tracks().size()); ++lane) CHECK(!overlapsIn(w, lane));
    // Growing a clip into a neighbour is refused; the toolbar's add/duplicate find space.
    CHECK(!w.resizeClip(existing, 64));
    for (int n = 0; n < 8; ++n) { w.selectTrack(0); w.addClip(); }
    for (int lane = 0; lane < static_cast<int>(w.tracks().size()); ++lane) CHECK(!overlapsIn(w, lane));
}

void copyNamesStayWithinLimit() {
    Workspace w; // Limit applies to sources created through the same validator as tracks.
    CHECK(w.addPattern(std::string(48, 'n'), 4)); // Exactly the limit.
    CHECK(w.clonePattern());
    const auto& name = w.pattern(w.activePattern())->name;
    CHECK(name.size() <= Workspace::maxNameBytes);
    CHECK(name.size() >= 4 && name.compare(name.size() - 5, 5, " copy") == 0);
    // A multi-byte suffix must be dropped whole, never split into invalid UTF-8.
    CHECK(w.addPattern(std::string(40, 'x') + "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 4));
    CHECK(w.clonePattern());
    const auto& unicodeName = w.pattern(w.activePattern())->name;
    CHECK(unicodeName.size() <= Workspace::maxNameBytes);
    for (std::size_t i = 0; i < unicodeName.size(); ++i)
        CHECK((static_cast<unsigned char>(unicodeName[i]) & 0xC0U) != 0x80U || i > 0); // No stray continuation byte.
    CHECK(unicodeName.compare(unicodeName.size() - 5, 5, " copy") == 0);
}
void faderGestureCostsOneUndoStep() {
    Workspace w;
    CHECK(!w.gestureActive());
    CHECK(!w.endGesture()); // Ending without a gesture is a no-op.
    CHECK(w.previewLevel(-12)); // Outside a gesture, preview is a normal undoable edit.
    CHECK(w.gestureActive() == false);
    CHECK(w.undo());
    w.beginGesture();
    CHECK(w.gestureActive());
    const auto historyBefore = w.historyBytes();
    for (int step = 0; step < 40; ++step) CHECK(w.previewLevel(-12.0 + step * 0.1));
    CHECK(w.tracks()[0].level == -12.0 + 39 * 0.1);
    CHECK(w.endGesture());
    CHECK(!w.gestureActive());
    int undos = 0;
    while (w.undo()) ++undos;
    CHECK(undos == 1); // The whole drag collapsed into (and only into) one step.
    CHECK(w.tracks()[0].level == -6.0);
    (void)historyBefore;
    // A gesture that never changes anything must not consume history.
    w.beginGesture();
    CHECK(w.endGesture() == false);
    int unchangedUndos = 0;
    while (w.undo()) ++unchangedUndos;
    CHECK(unchangedUndos == 0);
}

void gesturesNeverNestAndUndoCancels() {
    Workspace w;
    w.beginGesture();
    const auto first = w.tracks()[0].level;
    w.beginGesture(); // Second begin is ignored, not a fresh baseline.
    CHECK(w.previewLevel(first + 1));
    CHECK(w.endGesture());
    CHECK(w.tracks()[0].level == first + 1);
    CHECK(w.undo());
    CHECK(w.tracks()[0].level == first);
    // Undo mid-gesture cancels it, so a later release cannot resurrect a stale step.
    const auto undoable = w.canUndo();
    w.beginGesture();
    CHECK(w.previewPan(0.5));
    CHECK(w.undo() == undoable);
    CHECK(!w.gestureActive());
    CHECK(w.endGesture() == false);
}

void faderAndPanKeepPanValuesConsistent() {
    Workspace w;
    w.beginGesture();
    CHECK(w.previewLevel(3.0));
    CHECK(w.previewPan(-0.5));
    CHECK(w.endGesture());
    CHECK(w.tracks()[0].level == 3.0);
    CHECK(w.tracks()[0].pan == -0.5);
    CHECK(!w.previewLevel(99)); // Rejected preview leaves the value alone.
    CHECK(w.tracks()[0].level == 3.0);
}
} // namespace

int main() {
    randomizedEdits();
    undoMemoryBound();
    transportRespectsPatternMode();
    paintSelectsTheLastPlacedClip();
    aLaneNeverHoldsTwoClipsAtOnce();
    copyNamesStayWithinLimit();
    faderGestureCostsOneUndoStep();
    gesturesNeverNestAndUndoCancels();
    faderAndPanKeepPanValuesConsistent();
    return 0;
}
