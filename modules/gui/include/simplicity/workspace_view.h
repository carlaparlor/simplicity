#pragma once
#include <simplicity/workspace.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <memory>
#include <set>

namespace simplicity {
enum class ShellAction { playPause, stop, newSession, demo, addTrack, addClip, remove,
                         duplicate, undo, redo, browser, mixer, help };
// Message-thread-only composition root. Owns UI state, never touches an audio callback.
class WorkspaceView final : public juce::Component, public juce::DragAndDropContainer, private juce::KeyListener {
public:
    WorkspaceView();
    ~WorkspaceView() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void perform(ShellAction);
    [[nodiscard]] const Workspace& workspace() const noexcept;
    // Drag-and-drop description shared by pattern cards (source) and the playlist
    // (target); "pattern:<id>". Keep both sides on this one constant.
    static constexpr const char* patternDragPrefix = "pattern:";
    // Named child IDs of the interactive surfaces, so control tests target public
    // contract rather than private class layout.
    static constexpr const char* playlistID = "playlist";
    static constexpr const char* patternCardIdPrefix = "pattern-card-";
    // Every component ID (not just buttons) reachable from this view, so tests can
    // assert that each documented interactive surface still exists.
    [[nodiscard]] std::set<juce::String> interactiveControlIds() const;
    // Exercises the playlist surface directly (paint gesture, pattern drop) and
    // returns an error message, or empty on success. Message-thread only.
    [[nodiscard]] juce::String runPlaylistContractTest();
    // Real controls/layout/render integration test; returns an error message, or empty on success.
    [[nodiscard]] juce::String runSmokeTest();
private:
    bool keyPressed(const juce::KeyPress&, juce::Component*) override;
    class Impl;
    std::unique_ptr<Impl> impl_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WorkspaceView)
};
} // namespace simplicity
