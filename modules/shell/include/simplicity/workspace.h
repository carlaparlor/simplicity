#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace simplicity {
// UI-only session sketch. No audio, media ownership, persistence or audio-thread use.
struct PatternNote {
    int tick{}, length{24}, pitch{60}, channel{3}, velocity{100};
    bool operator==(const PatternNote&) const = default;
};
struct Pattern {
    int id{}, length{384}, colour{};
    std::string name;
    std::vector<PatternNote> notes;
    bool operator==(const Pattern&) const = default;
};
struct SketchClip {
    int id{};
    double beat{}, length{};
    int pattern{};
    bool muted{};
    double offset{};
    bool operator==(const SketchClip&) const = default;
};
struct SketchTrack {
    std::string name;
    int colour{};
    bool muted{}, solo{};
    double level{-6.0}, pan{};
    std::vector<SketchClip> clips;
    bool operator==(const SketchTrack&) const = default;
};
class Workspace final {
public:
    static constexpr double duration = 64.0;
    static constexpr int maxTracks = 24, maxPatterns = 128, ticksPerBeat = 96, maxNotes = 512;
    // Undo history is bounded by depth AND by approximate bytes, so a session at the
    // documented caps cannot retain unbounded snapshot memory (docs/modules/shell.md).
    static constexpr std::size_t maxUndoDepth = 64, maxUndoBytes = 32U * 1024U * 1024U;
    static constexpr std::size_t maxNameBytes = 48; // One rule for tracks and sources.
    [[nodiscard]] const std::vector<Pattern>& patterns() const noexcept { return state_.patterns; }
    [[nodiscard]] const Pattern* pattern(int id) const noexcept;
    [[nodiscard]] int activePattern() const noexcept { return state_.activePattern; }
    bool selectPattern(int id) noexcept;
    bool addPattern(std::string name, int beats = 4);
    bool renamePattern(std::string name);
    bool clonePattern();
    bool deletePattern(); // Reject in-use sources, without modifying history.
    bool makeUnique();
    bool addNote(PatternNote note);
    bool removeNote(int index);
    bool resizeNote(int index,int length);
    bool paintPattern(int lane, const std::vector<double>& beats); // Atomic, deduplicated stroke.
    bool placePattern(int lane, double beat);
    bool clonePlacement(int id, int lane, double beat);
    bool resizeClip(int id, double beats);
    bool sliceClip(int id, double beat);
    bool toggleClipMute(int id);
    // A lane holds at most one clip at any instant. Every operation that places, moves,
    // clones, resizes or slices resolves the overlap by withdrawing the arriving clip
    // (never the clip that was already there), so a drag can never stack clips and the
    // renderer never has to choose which of two clips at the same span to show.
    bool moveClipTo(int id, int lane, double beat, bool useSnap = true);
    // True when `id` (0 for "a new clip") could sit at beat..beat+length in `lane`.
    [[nodiscard]] bool spanIsFree(int lane, double beat, double length, int ignoreId = 0) const noexcept;
    // Total clips in one lane, for callers that enforce their own ceilings.
    [[nodiscard]] std::size_t clipCount(int lane) const noexcept;
    // Lane holding `id`, or -1. Internal bookkeeping made public because the overlap
    // rules above are expressed in terms of it (and tests assert those rules).
    [[nodiscard]] int clipLane(int id) const noexcept;
    // Nearest span of `length` beats in `lane` that holds no clip, searching outward from
    // `beat` (ties prefer the later start). Absent when the lane has no room left.
    [[nodiscard]] std::optional<double> nearestFreeSpan(int lane, double beat, double length) const noexcept;
    bool patternMode{}; // Visual transport only, not undo state.
    void deselectClip() noexcept { state_.selectedClip = 0; }
    Workspace();
    [[nodiscard]] const std::vector<SketchTrack>& tracks() const noexcept { return state_.tracks; }
    [[nodiscard]] const std::string& title() const noexcept { return state_.title; }
    [[nodiscard]] double bpm() const noexcept { return state_.bpm; }
    [[nodiscard]] int selectedTrack() const noexcept { return state_.selectedTrack; }
    [[nodiscard]] int selectedClip() const noexcept { return state_.selectedClip; }
    [[nodiscard]] const SketchClip* clip(int id) const noexcept;
    [[nodiscard]] bool canUndo() const noexcept { return !undo_.empty(); }
    // Approximate bytes retained by undo/redo; never exceeds maxUndoBytes.
    [[nodiscard]] std::size_t historyBytes() const noexcept;
    [[nodiscard]] bool canRedo() const noexcept { return !redo_.empty(); }
    [[nodiscard]] bool playing() const noexcept { return playing_; }
    [[nodiscard]] double position() const noexcept { return position_; }
    bool loop{true}; // UI-thread only; visual loop spans the 16-bar sketch.
    double grid{1.0}; // Beats; zero disables snap.
    void togglePlay() noexcept;
    void stop() noexcept;
    void advance(double seconds) noexcept;
    bool seek(double beat) noexcept;
    void newSession();
    void resetDemo();
    bool setTitle(std::string title);
    bool setBpm(double bpm);
    bool addTrack(std::string name);
    bool removeTrack();
    bool selectTrack(int index) noexcept;
    bool selectClip(int id) noexcept;
    bool renameTrack(std::string name);
    bool setLevel(double level);
    bool setPan(double pan);
    // Continuous controls (fader/knob drags). beginGesture() captures the pre-gesture
    // state once, preview*() updates the value without history while that gesture is
    // active, and endGesture() records exactly one undo step. Outside a gesture,
    // preview*() behaves like set*(). Gestures are UI-thread only and never nest.
    void beginGesture() noexcept;
    bool endGesture();
    [[nodiscard]] bool gestureActive() const noexcept { return gesture_ != nullptr; }
    bool previewLevel(double level);
    bool previewPan(double pan);
    bool toggleMute();
    bool toggleSolo();
    bool addClip();
    bool duplicateClip();
    bool removeClip();
    bool undo();
    bool redo();
    [[nodiscard]] static double snapped(double beat, double grid) noexcept;
private:
    struct State {
        std::vector<SketchTrack> tracks;
        std::vector<Pattern> patterns;
        int activePattern{}, nextPattern{1};
        std::string title{"Untitled session"};
        double bpm{120.0};
        int selectedTrack{-1}, selectedClip{}, nextId{1};
        bool operator==(const State&) const = default;
    } state_;
    std::vector<State> undo_, redo_;
    std::size_t undoBytes_{};
    std::unique_ptr<State> gesture_; // Pre-gesture state, owned only while dragging.
    bool playing_{};
    double position_{};
    [[nodiscard]] std::size_t snapshotBytes(const State&) const noexcept;
    void pushHistory(const State& snapshot);
    void remember();
    void seedPatterns();
    [[nodiscard]] double transportLength() const noexcept;
    [[nodiscard]] bool hasTrack() const noexcept;
};
} // namespace simplicity
