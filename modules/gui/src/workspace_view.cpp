#include <simplicity/workspace_view.h>
#include <simplicity/ui_style.h>
#include <simplicity/browser_panel.h>
#include <simplicity/pattern_panel.h>
#include <algorithm>
#include <cmath>
#include <functional>

namespace simplicity {
namespace {
const auto bg = ui::background, panel = ui::panel, line = ui::border, ink = ui::foreground, muted = ui::secondary;
const juce::Colour trackColours[]{juce::Colour{0xffa4c98e}, juce::Colour{0xffcba57e}, juce::Colour{0xff8daabf}, juce::Colour{0xffb1a0c9}};
constexpr int rowHeight = 64;
juce::String number(int n) { return juce::String(n).paddedLeft('0', 2); }
class Canvas final : public juce::Component, public juce::DragAndDropTarget {
public:
    enum class Tool { draw, paint, select, erase, mute, slice, zoom };
    Workspace& model;
    std::function<void()> changed, edit, zoomRequested;
    double beatWidth{12};
    int laneHeight{72};
    bool panning{};
    std::function<void(double,double)> zoomAt;
    std::function<void(double)> heightZoom;
    std::function<void()> panStart;
    std::function<void(int,int)> panBy;
    Tool tool{Tool::draw};
    int dragged{}, dragRow{-1}, targetRow{-1};
    double dragStart{}, preview{}, previewLength{};
    juce::Point<float> pressPoint; // Where the button went down, for the movement threshold.
    bool cloning{}, trimming{}, freeSnap{}, painting{};
    // Distance from the grabbed point to the clip's left edge, so a drag moves by the
    // same amount the mouse moved instead of snapping the clip under the cursor.
    float dragGrabOffset{};
    // Trimming is an explicit 6 px edge with its own cursor; the body always moves.
    static constexpr float trimZone = 6.0F;
    int hovered{}; // Clip under the cursor, for the trim cursor and hover feedback.
    double paintAnchor{};
    std::vector<double> stroke;
    explicit Canvas(Workspace& m):model(m){setName("Playlist. P draw, B paint, E select. Shift drag clones, Alt bypasses snap.");setWantsKeyboardFocus(true);setComponentID(WorkspaceView::playlistID);}
    juce::Rectangle<float> clipBounds(const SketchClip& c,int row) const {
        const bool active=dragged==c.id;
        const double at=active?preview:c.beat;
        return {static_cast<float>(at*beatWidth+1),static_cast<float>((active?targetRow:row)*laneHeight+5),static_cast<float>((active?previewLength:c.length)*beatWidth-2),static_cast<float>(laneHeight-10)};
    }
    void paint(juce::Graphics& g) override {
        g.fillAll(bg);
        for(int bar=0;bar<16;++bar){const int x=static_cast<int>(bar*4*beatWidth);if((bar/4)%2==0){g.setColour(juce::Colour(0xff181818));g.fillRect(x,0,static_cast<int>(4*beatWidth),getHeight());}g.setColour(line);g.drawVerticalLine(x,0,static_cast<float>(getHeight()));for(int b=1;b<4;++b){g.setColour(line.withAlpha(0.35F));g.drawVerticalLine(x+static_cast<int>(b*beatWidth),0,static_cast<float>(getHeight()));}}
        for(std::size_t row=0;row<model.tracks().size();++row){const auto& track=model.tracks()[row];g.setColour(line);g.drawHorizontalLine(static_cast<int>(row+1)*laneHeight-1,0,static_cast<float>(getWidth()));
            for(const auto& c:track.clips){const auto r=clipBounds(c,static_cast<int>(row));
                if(!g.getClipBounds().intersects(r.toNearestInt()))continue;
                const auto* p=model.pattern(c.pattern);if(!p)continue;
                drawPatternClip(g,*p,r,c.offset,dragged==c.id?previewLength:c.length,model.selectedClip()==c.id,track.muted||c.muted);
                if(hovered==c.id && dragged!=c.id && model.selectedClip()!=c.id){
                    g.setColour(ink.withAlpha(0.55F));g.drawRoundedRectangle(r.reduced(0.5F),2.0F,1.0F);
                }
                // The trim edge is explicit: show the grab handle when the cursor is there.
                if(hovered==c.id && r.getWidth()>2*trimZone+2){
                    g.setColour(ui::focus.withAlpha(0.75F));
                    g.fillRect(r.getRight()-2.0F,r.getY()+3.0F,1.5F,r.getHeight()-6.0F);
                }
            }
        }
        if(painting){g.setColour(ink.withAlpha(0.22F));const auto* p=model.pattern(model.activePattern());if(p)for(auto at:stroke)g.fillRect(static_cast<float>(at*beatWidth),static_cast<float>(dragRow*laneHeight+5),static_cast<float>(p->length)/96*static_cast<float>(beatWidth),static_cast<float>(laneHeight-10));}
        // Two-tone playhead: a bright core over a dark 1 px shadow stays visible against
        // both the lane background and a clip's own contrast marks.
        const float head=static_cast<float>(model.position()*beatWidth);
        g.setColour(bg.withAlpha(0.9F));g.fillRect(head-1.0F,0.0F,3.0F,static_cast<float>(getHeight()));
        g.setColour(ink);g.fillRect(head,0.0F,1.0F,static_cast<float>(getHeight()));
    }
    const SketchClip* hit(juce::Point<float> at) const {
        // A one-pixel clip can be almost impossible to hit, so the click target is the
        // drawn box grown by 2 px on each side; overlapping candidates are impossible
        // because a lane never holds two clips at the same span.
        for(std::size_t row=0;row<model.tracks().size();++row)
            for(const auto& c:model.tracks()[row].clips)
                if(clipBounds(c,static_cast<int>(row)).expanded(2.0F,0.0F).contains(at)) return &c;
        return nullptr;
    }
    // Measured against the clip's committed (not preview) bounds, so the zone cannot
    // slide away from the cursor while the edge is being dragged.
    bool inTrimZone(const SketchClip& c,int row,juce::Point<float> at) const {
        const auto r=clipBounds(SketchClip{0,c.beat,c.length,0,false},row);
        return r.getWidth()>2*trimZone+2 && at.x>=r.getRight()-trimZone && at.x<=r.getRight()+2;
    }
    void mouseDown(const juce::MouseEvent& e) override {
        grabKeyboardFocus();pressPoint=e.position;panning=e.mods.isMiddleButtonDown();if(panning){dragged=0;painting=false;if(panStart)panStart();return;}dragged=0;painting=false;stroke.clear();dragRow=targetRow=e.y/laneHeight;freeSnap=e.mods.isAltDown();const double at=e.position.x/beatWidth;
        if(tool==Tool::zoom){if(zoomRequested)zoomRequested();return;}
        if(const auto* found=hit(e.position)){const auto c=*found;model.selectClip(c.id);model.selectPattern(c.pattern);
            if(e.mods.isRightButtonDown() || tool==Tool::erase){model.removeClip();changed();return;}
            if(tool==Tool::mute){model.toggleClipMute(c.id);changed();return;}
            if(tool==Tool::slice){model.sliceClip(c.id,snapAt(at));changed();return;}
            dragged=c.id;dragStart=c.beat;preview=c.beat;previewLength=c.length;cloning=e.mods.isShiftDown();
            dragGrabOffset=e.position.x-static_cast<float>(c.beat*beatWidth);
            const int row=model.clipLane(c.id);
            trimming=!cloning && row>=0 && inTrimZone(c,row,e.position);
            changed();return;
        }
        if(dragRow<0 || dragRow>=static_cast<int>(model.tracks().size()))return;
        model.selectTrack(dragRow);
        // A plain press in Draw/Paint only selects the lane and positions the playhead;
        // it must never create a clip, or clearing a selection would leave clips behind.
        // Creating is an explicit drag (mouseUp commits the stroke), the toolbar button,
        // or a double-click.
        // Only the tools that do not create clips scrub the transport on an empty lane;
        // in Draw/Paint the press is a stroke anchor, so the playhead stays put.
        if(e.mods.isRightButtonDown()){model.seek(at);changed();return;}
        if(tool==Tool::draw || tool==Tool::paint){
            // Arm a stroke; it only becomes an edit once the cursor actually moves.
            painting=true;paintAnchor=snapAt(at);stroke={paintAnchor};
        } else model.seek(at);
        changed();
    }
    void mouseMove(const juce::MouseEvent& e) override {
        const auto* c=hit(e.position);
        const int row=c!=nullptr?model.clipLane(c->id):-1;
        const bool edge=c!=nullptr && row>=0 && inTrimZone(*c,row,e.position);
        setMouseCursor(edge?juce::MouseCursor::LeftRightResizeCursor
                           :c!=nullptr?juce::MouseCursor::DraggingHandCursor
                                      :juce::MouseCursor::NormalCursor);
        const int next=hovered;
        if(c!=nullptr) hovered=c->id; else hovered=0;
        if(next!=hovered) repaint();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if(panning){if(panBy)panBy(e.getDistanceFromDragStartX(),e.getDistanceFromDragStartY());return;}
        // A clip drag always wins over a pending stroke: previously paint mode swallowed
        // every drag, so a clip could not be moved at all while Paint was selected.
        if(painting && dragged==0 && !strokeMovedEnough(e)){return;}
        if(painting){const auto* p=model.pattern(model.activePattern());if(!p)return;
            // Repeats follow the drag in either direction from the fixed anchor, so a
            // right-to-left stroke paints the same span as a left-to-right one.
            const double length=static_cast<double>(p->length)/96;const double limit=Workspace::duration-length;
            const double end=snapAt(e.position.x/beatWidth);stroke.clear();
            if(end>=paintAnchor)for(double at=paintAnchor;at<=end && at<=limit;at+=length)stroke.push_back(at);
            else for(double at=paintAnchor;at>=end && at>=0;at-=length)stroke.push_back(at);
            repaint();return;}
        if(const auto* c=model.clip(dragged)){
            // Moving is measured from the grab point, not from the clip's origin, so the
            // clip stays under the cursor and a 2 px wobble does not teleport it.
            const double target=e.position.x-dragGrabOffset;
            // Same reason as the stroke threshold: derive the drag from the recorded press
            // point instead of trusting the event's own drag-start.
            const double delta=static_cast<double>(e.position.x-pressPoint.x)/beatWidth;
            const auto value=freeSnap?target/beatWidth:snapAt(target/beatWidth);
            if(trimming){
                // Editing a length must snap the resulting edge, not the delta.
                const double edge=c->beat+c->length+delta;
                previewLength=std::clamp((freeSnap?c->length+delta:snapAt(edge)-c->beat),0.25,Workspace::duration-c->beat);
            } else {
                preview=std::clamp(value,0.0,Workspace::duration-c->length);
                targetRow=std::clamp(e.y/laneHeight,0,static_cast<int>(model.tracks().size())-1);
            }
            repaint();}
    }
    void mouseUp(const juce::MouseEvent&) override {
        if(panning){panning=false;return;}
        if(painting){
            painting=false;
            // A press without movement is a selection, not an edit: only a real stroke
            // places clips, so clicking a lane never leaves an unwanted clip behind.
            if(stroke.size()>1)model.paintPattern(dragRow,stroke);
            stroke.clear();changed();
        }
        if(dragged!=0){const int id=dragged;dragged=0;if(trimming)model.resizeClip(id,previewLength);else if(cloning)model.clonePlacement(id,targetRow,preview);else model.moveClipTo(id,targetRow,preview,!freeSnap);changed();}
    }
    void mouseWheelMove(const juce::MouseEvent& e,const juce::MouseWheelDetails& wheel) override {
        if(wheel.deltaY==0)return;
        if(e.mods.isCtrlDown()){if(zoomAt)zoomAt(wheel.deltaY>0?1.25:0.8,static_cast<double>(e.position.x)/std::max(1,getWidth()));}
        else if(e.mods.isAltDown()){if(heightZoom)heightZoom(wheel.deltaY>0?1.1:1/1.1);}
        else juce::Component::mouseWheelMove(e,wheel);
    }
    // model.grid is the snap *width* in beats (4, 0.5, 0.25, 0 = off), so quantising to it
    // is snapped(beat, width). Passing it as a step would divide by the grid instead.
    double snapAt(double beat) const {
        return model.grid>0?Workspace::snapped(beat,model.grid):beat;
    }
    // A stroke exists only once the cursor has left the press point by a few pixels.
    // Measured against the point recorded in mouseDown rather than the event's own
    // drag-start, so a synthetic or re-based event cannot silently suppress a stroke.
    bool strokeMovedEnough(const juce::MouseEvent& e) const {
        static constexpr float threshold=4.0F;
        return std::abs(e.position.x-pressPoint.x)>=threshold
            || std::abs(e.position.y-pressPoint.y)>=threshold;
    }
    static int draggedPatternId(const juce::var& description) {
        const auto text=description.toString();
        return text.startsWith(WorkspaceView::patternDragPrefix) ? text.fromFirstOccurrenceOf(":",false,false).getIntValue() : 0;
    }
    bool isInterestedInDragSource(const SourceDetails& details) override {
        const int id=draggedPatternId(details.description);
        return id!=0 && model.pattern(id)!=nullptr;
    }
    void itemDropped(const SourceDetails& details) override {
        if(!isInterestedInDragSource(details))return;
        // Reject a drop outside the lanes or the workspace instead of silently no-oping.
        const int lane=details.localPosition.y/laneHeight;
        if(lane<0 || lane>=static_cast<int>(model.tracks().size()))return;
        if(!model.selectPattern(draggedPatternId(details.description)))return;
        if(!model.placePattern(lane,details.localPosition.x/beatWidth))return;
        changed();
    }
    void mouseDoubleClick(const juce::MouseEvent& e) override {if(const auto* c=hit(e.position)){model.selectPattern(c->pattern);if(edit)edit();}}
};
class ResizeGrip final : public juce::Component {
public:
    std::function<void(int)> resize;
    int last{};
    bool vertical{};
    explicit ResizeGrip(bool v=false):vertical(v){setMouseCursor(v?juce::MouseCursor::UpDownResizeCursor:juce::MouseCursor::LeftRightResizeCursor);setName("Resize panel");}
    void mouseDown(const juce::MouseEvent&) override {last=0;}
    void mouseDrag(const juce::MouseEvent& e) override {const int value=vertical?e.getDistanceFromDragStartY():e.getDistanceFromDragStartX();if(resize)resize(value-last);last=value;}
};
class ScrollingView final : public juce::Viewport {
public:
    std::function<void()> scrolled;
    void visibleAreaChanged(const juce::Rectangle<int>&) override { if (scrolled) scrolled(); }
};
class TrackName final : public juce::Label {
public:
    std::function<void()> selected;
    bool active{};
    TrackName() { setEditable(false, true); setFont(ui::font(14)); setBorderSize({0, 8, 0, 6}); }
    void mouseDown(const juce::MouseEvent& e) override { if (selected) selected(); juce::Label::mouseDown(e); }
    void paint(juce::Graphics& g) override { if (active) { g.setColour(ui::selected); g.fillRoundedRectangle(getLocalBounds().toFloat(), ui::cornerRadius); } juce::Label::paint(g); }
};
class TrackHeaders final : public juce::Component {
public:
    Workspace& model; std::function<void()> changed; int scroll{}, laneHeight{72};
    juce::OwnedArray<TrackName> names;
    juce::OwnedArray<juce::TextButton> mute, solo;
    explicit TrackHeaders(Workspace& m) : model(m) {}
    void refresh() {
        if (names.size() != static_cast<int>(model.tracks().size())) {
            names.clear(); mute.clear(); solo.clear();
            for (int i = 0; i < static_cast<int>(model.tracks().size()); ++i) {
                auto* n = names.add(new TrackName()); auto* m = mute.add(new juce::TextButton("M")); auto* s = solo.add(new juce::TextButton("S"));
                addAndMakeVisible(n); addAndMakeVisible(m); addAndMakeVisible(s);
                n->selected = [this, i] { model.selectTrack(i); changed(); };
                n->onTextChange = [this, i] { model.selectTrack(i); model.renameTrack(names[i]->getText().toStdString()); changed(); };
                m->onClick = [this, i] { model.selectTrack(i); model.toggleMute(); changed(); };
                s->onClick = [this, i] { model.selectTrack(i); model.toggleSolo(); changed(); };
                n->setTooltip("Select track; double-click to rename"); m->setTooltip("Mute (sketch state)"); s->setTooltip("Solo (sketch state)");
            }
        }
        for (int i = 0; i < names.size(); ++i) {
            const auto& t = model.tracks()[static_cast<std::size_t>(i)];
            if (!names[i]->isBeingEdited()) names[i]->setText(t.name, juce::dontSendNotification);
            names[i]->active = model.selectedTrack() == i; names[i]->setName("Track " + juce::String(t.name)); names[i]->repaint();
            mute[i]->setToggleState(t.muted, juce::dontSendNotification); solo[i]->setToggleState(t.solo, juce::dontSendNotification);
            mute[i]->setTitle("Mute " + juce::String(t.name)); solo[i]->setTitle("Solo " + juce::String(t.name));
        }
        resized(); repaint();
    }
    void resized() override {for(int i=0;i<names.size();++i){const int y=i*laneHeight-scroll;const int height=std::min(24,laneHeight/3);names[i]->setBounds(30,y+6,getWidth()-42,height);mute[i]->setBounds(30,y+height+14,24,20);solo[i]->setBounds(60,y+height+14,24,20);}}
    void paint(juce::Graphics& g) override {
        g.fillAll(panel);
        for (int i = 0; i < names.size(); ++i) {
            const int y = i*laneHeight-scroll; const auto colour = trackColours[model.tracks()[static_cast<std::size_t>(i)].colour % 4];
            ui::glyph(g, ui::Glyph::wave, {8, static_cast<float>(y+15), 16, 16}, colour);
            ui::label(g, number(i+1), {8,y+37,20,20},14, muted);
            g.setColour(line.withAlpha(0.5F)); g.drawHorizontalLine(y+laneHeight-1, 0, static_cast<float>(getWidth()));
        }
    }
};
class Channel final : public juce::Component {
public:
    Workspace& model; int index; std::function<void()> changed;
    juce::TextButton select, mute{"M"}, solo{"S"}; juce::Slider level, pan;
    Channel(Workspace& m, int i) : model(m), index(i) {
        for (auto* c : std::initializer_list<juce::Component*>{&select,&mute,&solo,&level,&pan}) addAndMakeVisible(c);
        level.setSliderStyle(juce::Slider::LinearVertical); level.setTextBoxStyle(juce::Slider::TextBoxBelow,false,68,21); level.setRange(-60,6,0.1); level.setTextValueSuffix(" dB"); level.setDoubleClickReturnValue(true,0);
        level.setName("Track level, dB"); level.setTooltip("Track level (visual sketch only)");
        // A drag tracks the value live but records exactly one history step on release;
        // otherwise one fader gesture would consume the whole 64-step undo budget.
        level.onDragStart = [this] { model.selectTrack(index); model.beginGesture(); };
        level.onValueChange = [this] { model.selectTrack(index); model.previewLevel(level.getValue()); if (changed) changed(); };
        level.onDragEnd = [this] { model.selectTrack(index); model.endGesture(); if (changed) changed(); };
        pan.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);pan.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);pan.setRange(-1,1,0.01);pan.setDoubleClickReturnValue(true,0);pan.setName("Channel pan");pan.setTooltip("Pan, MIDI workspace state only; no audio engine");
        pan.onDragStart=[this]{model.selectTrack(index);model.beginGesture();};
        pan.onValueChange=[this]{model.selectTrack(index);model.previewPan(pan.getValue());if(changed)changed();};
        pan.onDragEnd=[this]{model.selectTrack(index);model.endGesture();if(changed)changed();};
        select.onClick = [this] { model.selectTrack(index); changed(); };
        mute.onClick = [this] { model.selectTrack(index); model.toggleMute(); changed(); };
        solo.onClick = [this] { model.selectTrack(index); model.toggleSolo(); changed(); };
        mute.setTooltip("Mute (sketch state)"); solo.setTooltip("Solo (sketch state)");
    }
    void refresh() { const auto& t = model.tracks()[static_cast<std::size_t>(index)]; select.setButtonText(t.name); select.setToggleState(model.selectedTrack()==index,juce::dontSendNotification); mute.setToggleState(t.muted,juce::dontSendNotification); solo.setToggleState(t.solo,juce::dontSendNotification); if (!level.isMouseButtonDown()) level.setValue(t.level,juce::dontSendNotification); if(!pan.isMouseButtonDown())pan.setValue(t.pan,juce::dontSendNotification);repaint(); }
    void resized() override { select.setBounds(4,7,getWidth()-8,27); mute.setBounds(8,43,26,22); solo.setBounds(42,43,26,22); pan.setBounds(23,68,32,32);level.setBounds(3,106,64,getHeight()-111); }
    void paint(juce::Graphics& g) override {
        const auto tint=patternColour(model.tracks()[static_cast<std::size_t>(index)].colour);
        g.setGradientFill(juce::ColourGradient(tint.interpolatedWith(panel,0.64F),0,0,tint.interpolatedWith(bg,0.78F),static_cast<float>(getWidth()),0,false));g.fillAll();
        g.setColour(line);g.drawVerticalLine(getWidth()-1,0,static_cast<float>(getHeight()));
        for(int tick=0;tick<6;++tick){const int y=112+tick*std::max(1,getHeight()-150)/5;g.setColour(ui::secondary.withAlpha(0.4F));g.drawHorizontalLine(y,6,15);}

        g.setColour(bg); g.fillRoundedRectangle(static_cast<float>(getWidth()-9),109,4,static_cast<float>(std::max(1,getHeight()-149)),2);
    }
};
class HelpPanel final : public juce::Component {
public:
    juce::TextButton close{"Close"};
    HelpPanel() { addAndMakeVisible(close); setAlwaysOnTop(true); }
    void resized() override { close.setBounds(getWidth()/2+115,getHeight()/2+150,105,32); }
    void paint(juce::Graphics& g) override {
        g.fillAll(bg.withAlpha(0.95F)); auto r = juce::Rectangle<int>(getWidth()/2-250,getHeight()/2-210,500,410);
        g.setColour(panel); g.fillRoundedRectangle(r.toFloat(),6); r = r.reduced(30);
        ui::label(g,"Shortcuts",r.removeFromTop(42),28,ink,true);
        for (const auto& s : {"Space stop / play   Ctrl Space pause", "F6 Rack   F7 Piano   F9 Mixer   L PAT/SONG", "Alt F8 Browser   Alt P Patterns   Ctrl F Search", "P Draw   B Paint   C Slice   E Select   T Mute", "F4 New pattern   F2 Rename   Ctrl B Duplicate", "Shift drag clone   Alt bypass snap   Ctrl Z/Y undo"}) ui::label(g,s,r.removeFromTop(31),14);
        ui::label(g,"In-memory note editing. Audio engine not connected.",r.removeFromTop(40),14,muted);
        ui::label(g,"No audio, recording, import or project saving yet.",r.removeFromTop(28),14,muted);
    }
};
} // namespace

class WorkspaceView::Impl final : private juce::Timer, private juce::MenuBarModel {
public:
    WorkspaceView& owner; Workspace model; ui::Look look;
    juce::TooltipWindow tooltips{&owner,500};
    juce::MenuBarComponent menuBar{this};
    juce::Label title, position;
    juce::TextEditor tempo;
    ui::IconButton play{"Play",ui::Glyph::play}, stop{"Stop",ui::Glyph::stop}, record{"Record",ui::Glyph::record}, undo{"Undo",ui::Glyph::undo}, redo{"Redo",ui::Glyph::redo};
    ui::IconButton browserToggle{"Browser",ui::Glyph::tracks}, mixerToggle{"Mixer",ui::Glyph::mixer}, loop{"Loop",ui::Glyph::loop}, help{"Help",ui::Glyph::help};
    ui::IconButton addTrack{"Track",ui::Glyph::plus,true}, addClip{"Pattern",ui::Glyph::pattern,true}, duplicate{"Duplicate clip",ui::Glyph::duplicate}, remove{"Delete selection",ui::Glyph::trash}, zoomOut{"Zoom out",ui::Glyph::minus}, zoomIn{"Zoom in",ui::Glyph::plus};
    ui::IconButton preview{"Preview",ui::Glyph::help,true};
    juce::ComboBox snap;
    BrowserPanel browser;
    PatternPanel patterns{model}; PatternEditor editor{model};
    juce::TextButton mode{"SONG"}, rack{"Rack"}, piano{"Piano"}, picker{"Patterns"};
    juce::ComboBox tool;
    int dock{}, browserWidth{280}, patternWidth{228}, dockHeight{290}; bool showPatterns{true}, playlistMax{};
    ResizeGrip browserGrip, patternGrip, dockGrip{true};
    TimelineZoomBar timeZoom;VerticalZoomGrip verticalZoom;
    bool layingOut{};juce::Point<int> panOrigin;
    Canvas canvas{model}; ScrollingView lanes; TrackHeaders headers{model};
    juce::Component mixerContent; juce::Viewport mixerView;
    juce::OwnedArray<Channel> channels;
    HelpPanel helpPanel;
    bool showBrowser{true}, showMixer{true}, helpOpen{};
    double zoom{1}, previousTime{juce::Time::getMillisecondCounterHiRes()};
    juce::Rectangle<int> toolbarArea, browserArea, arrangementArea, rulerArea, mixerArea, statusArea;
    explicit Impl(WorkspaceView& o) : owner(o) {
        owner.setLookAndFeel(&look); owner.setWantsKeyboardFocus(true); owner.setFocusContainerType(juce::Component::FocusContainerType::keyboardFocusContainer); owner.setName("Simplicity workspace");
        for (auto* c : std::initializer_list<juce::Component*>{&title,&position,&tempo,&menuBar,&play,&stop,&record,&undo,&redo,&browserToggle,&mixerToggle,&loop,&help,&addTrack,&addClip,&duplicate,&remove,&zoomOut,&zoomIn,&preview,&snap,&browser,&patterns,&editor,&browserGrip,&patternGrip,&dockGrip,&mode,&rack,&piano,&picker,&tool,&lanes,&headers,&mixerView,&timeZoom,&verticalZoom}) owner.addAndMakeVisible(c);
        owner.addChildComponent(helpPanel);
        title.setFont(ui::font(14,true)); title.setEditable(false,true); title.setTooltip("Double-click to rename project"); title.onTextChange = [this] { model.setTitle(title.getText().toStdString()); refresh(); };
        position.setFont(ui::font(18)); position.setBorderSize({0,0,0,0}); position.setTooltip("Visual position: bar, beat, fraction");
        tempo.setName("Tempo, 40 to 240 BPM"); tempo.setFont(ui::font(14)); tempo.setInputRestrictions(3,"0123456789"); tempo.setBorder({5,8,4,4});
        tempo.onReturnKey = [this] { model.setBpm(tempo.getText().getDoubleValue()); refresh(); owner.grabKeyboardFocus(); };
        tempo.onFocusLost = [this] { model.setBpm(tempo.getText().getDoubleValue()); refresh(); };
        bind(play,ShellAction::playPause,"Visual play / pause (Ctrl Space); Space starts / stops"); play.getProperties().set("primary",true);
        bind(stop,ShellAction::stop,"Stop and return to start (Home)"); record.setEnabled(false); record.setTooltip("Recording is not available yet");
        bind(undo,ShellAction::undo,"Undo (Ctrl Z)"); bind(redo,ShellAction::redo,"Redo (Ctrl Y)");
        bind(browserToggle,ShellAction::browser,"Browser (Alt F8)"); bind(mixerToggle,ShellAction::mixer,"Mixer (F9)");
        bind(addTrack,ShellAction::addTrack,"Add an empty track"); bind(addClip,ShellAction::addClip,"Place active pattern at playhead");
        bind(duplicate,ShellAction::duplicate,"Duplicate selected clip (Ctrl B)"); bind(remove,ShellAction::remove,"Remove selected clip or lane; Delete key removes only clips");
        bind(help,ShellAction::help,"Help and shortcuts"); bind(preview,ShellAction::help,"Visual preview only: no audio, recording or saving. Open help for details.");
        preview.getProperties().set("flat",true);
        loop.onClick = [this] { model.loop = !model.loop; refresh(); }; loop.setTooltip("Loop the visual 16-bar sketch");
        menuBar.setComponentID("main-menu");menuBar.setName("Main menu: File, Edit, View, Help");menuBar.setWantsKeyboardFocus(true);
        snap.addItem("Bar",1); snap.addItem("1/2 beat",2); snap.addItem("1/4 beat",3); snap.addItem("Off",4); snap.setSelectedId(3,juce::dontSendNotification); model.grid = 0.25;
        snap.setName("Clip snap grid"); snap.setTooltip("Clip movement snap grid"); snap.onChange = [this] { const double values[]{4,0.5,0.25,0}; model.grid = values[std::clamp(snap.getSelectedId()-1,0,3)]; };
        zoomOut.onClick = [this] { zoomAt(0.8,timeZoom.start()+timeZoom.span()/2); };
        zoomIn.onClick = [this] { zoomAt(1.25,timeZoom.start()+timeZoom.span()/2); };
        lanes.setViewedComponent(&canvas,false); lanes.setScrollBarsShown(true,false); lanes.setScrollBarThickness(7);
        timeZoom.changed=[this]{zoom=1/timeZoom.span();owner.resized();};verticalZoom.scale=[this](double factor){zoomHeight(factor);};verticalZoom.reset=[this]{zoomHeight(72.0/canvas.laneHeight);};
        canvas.zoomAt=[this](double factor,double anchor){zoomAt(factor,anchor);};canvas.heightZoom=[this](double factor){zoomHeight(factor);};canvas.panStart=[this]{panOrigin=lanes.getViewPosition();};canvas.panBy=[this](int x,int y){lanes.setViewPosition(panOrigin.x-x,panOrigin.y-y);};
        lanes.scrolled = [this] { if(!layingOut)timeZoom.setRange(lanes.getViewPositionX()/(Workspace::duration*canvas.beatWidth),1/zoom);headers.scroll=lanes.getViewPositionY(); headers.resized(); headers.repaint(); owner.repaint(rulerArea); };
        canvas.zoomRequested=[this]{zoomIn.onClick();};canvas.changed = [this] { refresh(); }; headers.changed = [this] { refresh(); };
        patterns.changed=[this]{refresh();}; editor.changed=[this]{refresh();};
        patterns.edit=[this]{dock=2;showMixer=true;refresh();editor.grabKeyboardFocus();};canvas.edit=patterns.edit;
        rack.onClick=[this]{dock=1;showMixer=true;refresh();editor.grabKeyboardFocus();};piano.onClick=patterns.edit;
        picker.onClick=[this]{showPatterns=!showPatterns;refresh();};
        browserGrip.resize=[this](int delta){browserWidth=std::clamp(browserWidth+delta,240,360);owner.resized();};
        patternGrip.resize=[this](int delta){patternWidth=std::clamp(patternWidth-delta,190,300);owner.resized();};
        dockGrip.resize=[this](int delta){dockHeight=std::clamp(dockHeight-delta,210,350);owner.resized();};
        mode.onClick=[this]{model.patternMode=!model.patternMode;model.stop();refresh();};
        const char* tools[]{"Draw (P)","Paint (B)","Select (E)","Delete (D)","Mute (T)","Slice (C)","Zoom (Z)"};for(int n=0;n<7;++n)tool.addItem(tools[n],n+1);tool.setSelectedId(1,juce::dontSendNotification);tool.setName("Playlist editing tool");tool.onChange=[this]{canvas.tool=static_cast<Canvas::Tool>(tool.getSelectedId()-1);};
        mixerView.setViewedComponent(&mixerContent,false); mixerView.setScrollBarsShown(false,true); mixerView.setScrollBarThickness(7);
        helpPanel.close.onClick = [this] { owner.perform(ShellAction::help); };
        owner.sendLookAndFeelChange(); setIDs(); startTimerHz(30);
    }
    ~Impl() override {menuBar.setModel(nullptr); stopTimer(); owner.setLookAndFeel(nullptr); }
    void setIDs() {
        play.setComponentID("play"); stop.setComponentID("stop"); addTrack.setComponentID("add-track"); addClip.setComponentID("add-clip"); tempo.setComponentID("tempo"); snap.setComponentID("snap");
        duplicate.setComponentID("duplicate"); remove.setComponentID("remove"); browserToggle.setComponentID("browser"); mixerToggle.setComponentID("mixer");
    }
    enum MenuCommand {newProject=101,demoProject,saveProject,undoCommand=201,redoCommand,duplicateCommand,deleteCommand,
                      browserCommand=301,mixerCommand,patternsCommand,rackCommand,pianoCommand,helpCommand=401};
    juce::StringArray getMenuBarNames() override {return {"File","Edit","View","Help"};}
    juce::PopupMenu getMenuForIndex(int index,const juce::String&) override {
        juce::PopupMenu menu;
        if(index==0){menu.addItem(newProject,"New project");menu.addItem(demoProject,"Demo project");menu.addSeparator();menu.addItem(saveProject,"Save (not available yet)",false);}
        else if(index==1){menu.addItem(undoCommand,"Undo    Ctrl Z",model.canUndo());menu.addItem(redoCommand,"Redo    Ctrl Y",model.canRedo());menu.addSeparator();menu.addItem(duplicateCommand,"Duplicate placement    Ctrl B",model.selectedClip()!=0);menu.addItem(deleteCommand,"Delete placement    Delete",model.selectedClip()!=0);}
        else if(index==2){menu.addItem(browserCommand,"Browser    Alt F8",true,showBrowser);menu.addItem(patternsCommand,"Patterns    Alt P",true,showPatterns);menu.addSeparator();menu.addItem(mixerCommand,"Mixer    F9",true,showMixer&&dock==0);menu.addItem(rackCommand,"Channel rack    F6",true,showMixer&&dock==1);menu.addItem(pianoCommand,"Piano roll    F7",true,showMixer&&dock==2);}
        else if(index==3)menu.addItem(helpCommand,"Help and shortcuts    F1");
        return menu;
    }
    void menuItemSelected(int command,int index) override {
        if(index==0){if(command==newProject)owner.perform(ShellAction::newSession);else if(command==demoProject)owner.perform(ShellAction::demo);}
        else if(index==1){if(command==undoCommand&&model.canUndo())owner.perform(ShellAction::undo);else if(command==redoCommand&&model.canRedo())owner.perform(ShellAction::redo);else if(command==duplicateCommand&&model.selectedClip()!=0)owner.perform(ShellAction::duplicate);else if(command==deleteCommand&&model.selectedClip()!=0){model.removeClip();refresh();}}
        else if(index==2){if(command==browserCommand)owner.perform(ShellAction::browser);else if(command==mixerCommand)owner.perform(ShellAction::mixer);else if(command==patternsCommand){showPatterns=!showPatterns;refresh();}else if(command==rackCommand)rack.onClick();else if(command==pianoCommand)piano.onClick();}
        else if(index==3&&command==helpCommand)owner.perform(ShellAction::help);
    }
    void bind(ui::IconButton& b, ShellAction action, const juce::String& tooltip) { b.setTooltip(tooltip); b.onClick = [this,action] { owner.perform(action); }; }
    void wireShortcuts(juce::Component& c) { c.addKeyListener(&owner); for (int n=0;n<c.getNumChildComponents();++n) wireShortcuts(*c.getChildComponent(n)); }
    void refresh() {
        title.setText(model.title(),juce::dontSendNotification);
        if (!tempo.hasKeyboardFocus(true)) tempo.setText(juce::String(model.bpm(),0),false);
        addClip.setEnabled(model.selectedTrack()>=0); duplicate.setEnabled(model.selectedClip()!=0); remove.setEnabled(model.selectedTrack()>=0);
        addTrack.setEnabled(model.tracks().size()<Workspace::maxTracks); undo.setEnabled(model.canUndo()); redo.setEnabled(model.canRedo());
        play.symbol = model.playing() ? ui::Glyph::pause : ui::Glyph::play; play.setName(model.playing() ? "Pause" : "Play"); play.setToggleState(model.playing(),juce::dontSendNotification); loop.setToggleState(model.loop,juce::dontSendNotification);
        browserToggle.setToggleState(showBrowser,juce::dontSendNotification); mixerToggle.setToggleState(showMixer,juce::dontSendNotification);
        headers.refresh(); patterns.refresh(); editor.piano=dock==2; editor.refresh(); mode.setButtonText(model.patternMode?"PAT":"SONG");
        if (channels.size()!=static_cast<int>(model.tracks().size())) { channels.clear(); for (int i=0;i<static_cast<int>(model.tracks().size());++i) { auto* c=channels.add(new Channel(model,i)); c->changed=[this]{refresh();}; mixerContent.addAndMakeVisible(c); c->sendLookAndFeelChange(); } }
        for (auto* c:channels) c->refresh();
        menuItemsChanged();wireShortcuts(owner); updatePosition(); owner.resized(); owner.repaint(); canvas.repaint();
    }
    void updatePosition() { const double p=model.position(); position.setText(number(static_cast<int>(p)/4+1)+" : "+number(static_cast<int>(p)%4+1)+" : "+number(static_cast<int>((p-std::floor(p))*100)),juce::dontSendNotification); }
    void timerCallback() override { const auto now=juce::Time::getMillisecondCounterHiRes(); const bool wasPlaying=model.playing(); model.advance((now-previousTime)/1000.0); previousTime=now; if (wasPlaying) { updatePosition(); canvas.repaint(); owner.repaint(rulerArea); if (!model.playing()) refresh(); } }
    void zoomAt(double factor,double anchor){timeZoom.zoom(factor,anchor);}
    void zoomHeight(double factor){if(!std::isfinite(factor)||factor<=0)return;const double top=static_cast<double>(lanes.getViewPositionY())/canvas.laneHeight;canvas.laneHeight=std::clamp(static_cast<int>(std::round(canvas.laneHeight*factor)),60,180);headers.laneHeight=canvas.laneHeight;owner.resized();lanes.setViewPosition(lanes.getViewPositionX(),static_cast<int>(top*canvas.laneHeight));}
    void layout() {
        const juce::ScopedValueSetter<bool> guard(layingOut,true);timeZoom.setRange(timeZoom.start(),1/zoom);const auto horizontalStart=timeZoom.start();
        auto area=owner.getLocalBounds();menuBar.setBounds(area.removeFromTop(24));toolbarArea=area.removeFromTop(62);statusArea=area.removeFromBottom(24);
        const int y=toolbarArea.getY()+15, transportX=(owner.getWidth()-112)/2;
        title.setBounds(12,y,136,32);undo.setBounds(160,y,30,32);redo.setBounds(196,y,30,32);
        stop.setBounds(transportX,y,32,32);play.setBounds(transportX+38,y,36,32);record.setBounds(transportX+80,y,32,32);loop.setBounds(transportX+124,y,32,32);
        mode.setBounds(transportX-130,y,54,32);tempo.setBounds(transportX-64,y,54,32);
        position.setBounds(transportX+174,y,146,32);snap.setBounds(transportX+336,y,104,32);
        const int right=owner.getWidth();browserToggle.setBounds(right-126,y,32,32);mixerToggle.setBounds(right-88,y,32,32);help.setBounds(right-50,y,32,32);
        browserArea=showBrowser && !playlistMax ? area.removeFromLeft(std::min(browserWidth,owner.getWidth()/4)) : juce::Rectangle<int>{}; browser.setVisible(!browserArea.isEmpty()); if(!browserArea.isEmpty())browser.setBounds(browserArea);
        const auto patternArea=showPatterns && !playlistMax?area.removeFromRight(patternWidth):juce::Rectangle<int>{};patterns.setVisible(!patternArea.isEmpty());if(!patternArea.isEmpty())patterns.setBounds(patternArea);
        mixerArea=showMixer && !playlistMax ? area.removeFromBottom(std::clamp(dockHeight,210,std::max(210,area.getHeight()/2))) : juce::Rectangle<int>{}; arrangementArea=area;
        browserGrip.setVisible(!browserArea.isEmpty());browserGrip.setBounds(browserArea.getRight()-3,browserArea.getY(),7,browserArea.getHeight());
        patternGrip.setVisible(!patternArea.isEmpty());patternGrip.setBounds(patternArea.getX()-3,patternArea.getY(),7,patternArea.getHeight());
        dockGrip.setVisible(!mixerArea.isEmpty());dockGrip.setBounds(mixerArea.getX(),mixerArea.getY()-3,mixerArea.getWidth(),7);
        auto top=area.removeFromTop(44); addTrack.setBounds(top.getX()+14,top.getY()+8,87,29); addClip.setBounds(top.getX()+107,top.getY()+8,93,29);
        duplicate.setBounds(top.getX()+212,top.getY()+8,30,29); remove.setBounds(top.getX()+248,top.getY()+8,30,29);
        zoomOut.setBounds(top.getRight()-75,top.getY()+8,27,29); zoomIn.setBounds(top.getRight()-42,top.getY()+8,27,29);
        tool.setBounds(top.getX()+286,top.getY()+8,114,29);
        const auto navigation=area.removeFromTop(18);timeZoom.setBounds(navigation.withTrimmedLeft(144).withTrimmedRight(18));verticalZoom.setBounds(navigation.getRight()-17,navigation.getY(),16,16);
        timeZoom.setVisible(true);verticalZoom.setVisible(true);
        rulerArea=area.removeFromTop(30); headers.setBounds(area.removeFromLeft(144)); lanes.setBounds(area);
        canvas.beatWidth=std::max(1.0,(lanes.getWidth()-10)/Workspace::duration)*zoom;
        canvas.setSize(static_cast<int>(std::ceil(Workspace::duration*canvas.beatWidth))+4,std::max(lanes.getHeight()-10,static_cast<int>(model.tracks().size())*canvas.laneHeight));
        lanes.setViewPosition(static_cast<int>(horizontalStart*Workspace::duration*canvas.beatWidth),lanes.getViewPositionY());timeZoom.setRange(lanes.getViewPositionX()/(Workspace::duration*canvas.beatWidth),1/zoom);
        headers.scroll=lanes.getViewPositionY(); headers.resized();
        mixerView.setVisible(!mixerArea.isEmpty() && dock==0);editor.setVisible(!mixerArea.isEmpty() && dock!=0);if(editor.isVisible())editor.setBounds(mixerArea);
        if(!mixerArea.isEmpty() && dock==0) { mixerView.setBounds(mixerArea.withTrimmedTop(32).withTrimmedLeft(84)); mixerContent.setSize(std::max(mixerView.getWidth(),channels.size()*80),mixerView.getHeight()-7); for(int n=0;n<channels.size();++n) channels[n]->setBounds(n*80,0,80,mixerContent.getHeight()); }
        rack.setBounds(14,statusArea.getY(),74,23);piano.setBounds(94,statusArea.getY(),74,23);picker.setBounds(174,statusArea.getY(),92,23);preview.setBounds(owner.getWidth()-102,statusArea.getY(),91,23); helpPanel.setBounds(owner.getLocalBounds()); helpPanel.setVisible(helpOpen);
    }
    void paint(juce::Graphics& g) {
        g.fillAll(bg); g.setColour(panel); g.fillRect(toolbarArea); g.setColour(line); g.drawHorizontalLine(toolbarArea.getBottom()-1,0,static_cast<float>(owner.getWidth()));
        g.drawVerticalLine(stop.getX()-8,static_cast<float>(toolbarArea.getY()+18),static_cast<float>(toolbarArea.getY()+44));
        g.drawVerticalLine(loop.getRight()+8,static_cast<float>(toolbarArea.getY()+18),static_cast<float>(toolbarArea.getY()+44));
        ui::label(g,"BPM",{tempo.getX(),toolbarArea.getY()+1,54,12},10,muted);
        if(!mixerArea.isEmpty() && dock==0) {
            g.setColour(panel); g.fillRect(mixerArea); g.setColour(line); g.drawHorizontalLine(mixerArea.getY(),static_cast<float>(mixerArea.getX()),static_cast<float>(mixerArea.getRight()));
            ui::label(g,"Mixer",{mixerArea.getX()+96,mixerArea.getY(),120,29},14,muted);
            const int x=mixerArea.getX()+9, y=mixerArea.getY()+34;
            ui::glyph(g,ui::Glyph::speaker,{static_cast<float>(x),static_cast<float>(y+2),17,17},muted); ui::label(g,"Master",{x+3,y+22,70,23},12);
            g.setColour(bg); g.fillRoundedRectangle(static_cast<float>(x+15),static_cast<float>(y+62),5,static_cast<float>(std::max(32,mixerArea.getHeight()-145)),2); g.fillRoundedRectangle(static_cast<float>(x+28),static_cast<float>(y+62),5,static_cast<float>(std::max(32,mixerArea.getHeight()-145)),2);
            ui::label(g,"-inf",{x+5,mixerArea.getBottom()-31,68,24},14,muted);
        }
        g.setColour(panel); g.fillRect(rulerArea); ui::label(g,"Tracks",rulerArea.withWidth(144).reduced(16,0),14,muted);
        const int origin=lanes.getX()-lanes.getViewPositionX();
        { juce::Graphics::ScopedSaveState saved(g); g.reduceClipRegion(rulerArea.withTrimmedLeft(144));
          for(int bar=0;bar<16;++bar) { const int x=origin+static_cast<int>(bar*4*canvas.beatWidth); ui::label(g,juce::String(bar+1),{x+6,rulerArea.getY(),45,30},12,bar%4==0 ? ink:muted); }
          const int px=origin+static_cast<int>(model.position()*canvas.beatWidth); g.setColour(ink); g.fillRoundedRectangle(static_cast<float>(px),static_cast<float>(rulerArea.getY()+22),5,7,1);
        }
        g.setColour(panel); g.fillRect(statusArea); ui::label(g,juce::String(static_cast<int>(model.tracks().size()))+" lanes  /  "+juce::String(static_cast<int>(model.patterns().size()))+" patterns",statusArea.withTrimmedLeft(282).withWidth(250),14,muted);
    }
};

WorkspaceView::WorkspaceView() { impl_=std::make_unique<Impl>(*this); setSize(1440,900); impl_->refresh(); }
WorkspaceView::~WorkspaceView()=default;
void WorkspaceView::paint(juce::Graphics& g) { impl_->paint(g); }
void WorkspaceView::resized() { if(impl_) impl_->layout(); }
const Workspace& WorkspaceView::workspace() const noexcept { return impl_->model; }
void WorkspaceView::perform(ShellAction action) {
    auto& i=*impl_;
    switch(action) {
        case ShellAction::playPause:i.model.togglePlay();break;
        case ShellAction::stop:i.model.stop();break;
        case ShellAction::newSession:i.model.newSession();break;
        case ShellAction::demo:i.model.resetDemo();break;
        case ShellAction::addTrack:i.model.addTrack("Track "+std::to_string(i.model.tracks().size()+1));break;
        case ShellAction::addClip:if(i.model.activePattern()==0)i.model.addPattern("Pattern 1");i.model.placePattern(i.model.selectedTrack(),std::min(i.model.position(),60.0));break;
        case ShellAction::remove:if(i.model.selectedClip()!=0)i.model.removeClip();else i.model.removeTrack();break;
        case ShellAction::duplicate:i.model.duplicateClip();break;
        case ShellAction::undo:i.model.undo();break;
        case ShellAction::redo:i.model.redo();break;
        case ShellAction::browser:i.showBrowser=!i.showBrowser;break;
        case ShellAction::mixer:if(i.dock==0)i.showMixer=!i.showMixer;else{i.dock=0;i.showMixer=true;}break;
        case ShellAction::help:i.helpOpen=!i.helpOpen;break;
    }
    i.refresh();
    if(action==ShellAction::help) { if(i.helpOpen)i.helpPanel.close.grabKeyboardFocus();else grabKeyboardFocus(); }
}
bool WorkspaceView::keyPressed(const juce::KeyPress& key) {
    auto& i=*impl_;const int c=key.getKeyCode();const auto mods=key.getModifiers();
    if(dynamic_cast<juce::TextEditor*>(juce::Component::getCurrentlyFocusedComponent())!=nullptr)return false;
    if(i.helpOpen){if(c==juce::KeyPress::escapeKey)perform(ShellAction::help);return true;}
    if(i.editor.hasKeyboardFocus(true) && i.editor.keyPressed(key))return true;
    const bool playlistContext=!(i.editor.hasKeyboardFocus(true)||i.mixerView.hasKeyboardFocus(true)||i.browser.hasKeyboardFocus(true)||i.patterns.hasKeyboardFocus(true));
    if(mods.isAltDown()){
        if(c==juce::KeyPress::F8Key){perform(ShellAction::browser);return true;}
        if(c=='P'){i.showPatterns=!i.showPatterns;i.refresh();return true;}
        return false;
    }
    if(c==juce::KeyPress::spaceKey){if(mods.isCtrlDown())i.model.togglePlay();else if(i.model.playing())i.model.stop();else i.model.togglePlay();i.refresh();return true;}
    if(mods.isCtrlDown()){
        if(c=='F'){i.showBrowser=true;i.playlistMax=false;i.refresh();i.browser.search.grabKeyboardFocus();return true;}
        if(c=='Z')perform(ShellAction::undo);else if(c=='Y')perform(ShellAction::redo);
        else if(c=='B' && playlistContext)perform(ShellAction::duplicate);
        else if(c=='D' && playlistContext){i.model.deselectClip();i.refresh();}
        else if(c=='S' || c=='N')perform(ShellAction::help); // Unavailable save/version, never reset or claim save.
        else return false;
        return true;
    }
    if(c==juce::KeyPress::F4Key){if(i.model.addPattern("Pattern "+std::to_string(i.model.patterns().size()+1))){i.showPatterns=true;i.refresh();i.patterns.beginRename();}return true;}
    if(c==juce::KeyPress::F2Key){if(i.mixerView.hasKeyboardFocus(true) && i.model.selectedTrack()>=0)i.headers.names[i.model.selectedTrack()]->showEditor();else {i.showPatterns=true;i.playlistMax=false;i.refresh();i.patterns.beginRename();}return true;}
    if(c==juce::KeyPress::F5Key){i.playlistMax=false;i.canvas.grabKeyboardFocus();i.refresh();return true;}
    if(c==juce::KeyPress::F6Key){i.rack.onClick();return true;}
    if(c==juce::KeyPress::F7Key){i.piano.onClick();return true;}
    if(c==juce::KeyPress::F9Key){perform(ShellAction::mixer);return true;}
    if(c==juce::KeyPress::returnKey){i.playlistMax=!i.playlistMax;i.refresh();return true;}
    if(c==juce::KeyPress::homeKey){i.model.stop();i.refresh();return true;}
    if(c==juce::KeyPress::deleteKey && i.model.selectedClip()!=0 && playlistContext){i.model.removeClip();i.refresh();return true;}
    if(playlistContext && (c==juce::KeyPress::pageUpKey||c==juce::KeyPress::pageDownKey)){i.zoomAt(c==juce::KeyPress::pageUpKey?1.25:0.8,i.timeZoom.start()+i.timeZoom.span()/2);return true;}
    if(playlistContext && mods.isShiftDown() && c>='1' && c<='4'){i.timeZoom.setRange(0,c=='4'?1:1.0/(1<<(c-'1'+1)));i.zoom=1/i.timeZoom.span();resized();return true;}
    if(c=='L'){i.mode.onClick();return true;}
    if(c=='?' || c==juce::KeyPress::F1Key){perform(ShellAction::help);return true;}
    if(c=='S' && i.mixerView.hasKeyboardFocus(true)){i.model.toggleSolo();i.refresh();return true;}
    if(!playlistContext)return false;
    const juce::String keys="PBEDTCZ";const int index=keys.indexOfChar(static_cast<juce::juce_wchar>(c));
    if(index>=0){i.tool.setSelectedId(index+1,juce::sendNotificationSync);return true;}
    return false;
}
bool WorkspaceView::keyPressed(const juce::KeyPress& key,juce::Component* source) {
    if(key.getKeyCode()==juce::KeyPress::returnKey&&source!=this)return false;
    return keyPressed(key);
}
namespace {
juce::Component* findById(juce::Component& root, const juce::String& id) {
    if (root.getComponentID() == id) return &root;
    for (int n = 0; n < root.getNumChildComponents(); ++n)
        if (auto* found = findById(*root.getChildComponent(n), id)) return found;
    return nullptr;
}
juce::MouseEvent playlistEvent(juce::Component& target, juce::Point<float> position, int mods) {
    return {juce::Desktop::getInstance().getMainMouseSource(), position, juce::ModifierKeys(mods), 1.0F,
            0, 0, 0, 0, &target, &target, juce::Time::getCurrentTime(), position,
            juce::Time::getCurrentTime(), 1, true};
}
} // namespace

std::set<juce::String> WorkspaceView::interactiveControlIds() const {
    // Every interactive surface carries a stable component ID, not only buttons: the
    // zoom grips and the playlist are plain components, and filtering on Button made
    // them unreachable to the GUI contract test.
    std::set<juce::String> ids;
    std::function<void(juce::Component&)> visit = [&](juce::Component& component) {
        if (component.getComponentID().isNotEmpty()) ids.insert(component.getComponentID());
        for (int n = 0; n < component.getNumChildComponents(); ++n) visit(*component.getChildComponent(n));
    };
    visit(const_cast<WorkspaceView&>(*this));
    return ids;
}

juce::String WorkspaceView::runPlaylistContractTest() {
    auto& i = *impl_;
    impl_->refresh();
    auto* playlist = findById(*this, playlistID);
    if (playlist == nullptr) return "Playlist surface missing";
    auto* canvas = dynamic_cast<juce::DragAndDropTarget*>(playlist);
    if (canvas == nullptr) return "Playlist is not a drop target";
    // Painting must work identically in both drag directions (and never silently no-op).
    for (const bool reverse : {false, true}) {
        perform(ShellAction::demo); // An empty session has no sources to paint with.
        if (!i.model.addTrack("Paint lane")) return "Track creation failed";
        impl_->refresh();
        // The snap width is what the gesture quantises to, so pin it to one beat instead of
        // inheriting the toolbar default and depending on where the pointer lands.
        i.model.grid = 1.0;
        const auto lane = i.model.tracks().size() - 1;
        const auto before = i.model.tracks()[lane].clips.size();
        const double anchor = reverse ? 20.0 : 4.0;
        const double finish = reverse ? 4.0 : 20.0;
        const auto y = static_cast<float>(lane * static_cast<std::size_t>(i.canvas.laneHeight)
                                          + i.canvas.laneHeight / 2);
        i.canvas.tool = Canvas::Tool::paint;
        const auto down = juce::Point<float>{static_cast<float>(anchor * i.canvas.beatWidth), y};
        const auto up = juce::Point<float>{static_cast<float>(finish * i.canvas.beatWidth), y};
        i.canvas.mouseDown(playlistEvent(i.canvas, down, juce::ModifierKeys::leftButtonModifier));
        i.canvas.mouseDrag(playlistEvent(i.canvas, up, juce::ModifierKeys::leftButtonModifier));
        i.canvas.mouseUp(playlistEvent(i.canvas, up, juce::ModifierKeys::leftButtonModifier));
        // Seeded source 1 is four beats, so beats 4..20 inclusive is five placements.
        const auto placed = i.model.tracks()[lane].clips.size() - before;
        if (placed != 5) {
            // Report the real geometry: a silent failure here is otherwise unguessable.
            return (reverse ? "Reverse paint gesture: " : "Paint gesture: ")
                 + juce::String("placed ") + juce::String(static_cast<int>(placed))
                 + " clips (lane " + juce::String(static_cast<int>(lane)) + "/"
                 + juce::String(static_cast<int>(i.model.tracks().size()))
                 + ", beatWidth " + juce::String(i.canvas.beatWidth, 3)
                 + ", laneHeight " + juce::String(i.canvas.laneHeight)
                 + ", grid " + juce::String(i.model.grid, 3)
                 + ", view height " + juce::String(i.lanes.getHeight())
                 + ", canvas height " + juce::String(i.canvas.getHeight()) + ")";
        }
        perform(ShellAction::undo);
        if (i.model.tracks()[lane].clips.size() != before) return "Paint gesture was not one undo step";
    }
    // Dropping a source places exactly one clip and selects it; out-of-range drops are ignored.
    perform(ShellAction::demo);
    impl_->refresh();
    const auto lanes = i.model.tracks().size();
    const int source = i.model.patterns().front().id;
    // Demo lane 0 is packed, so a drop there is legitimately refused now. Drop into an
    // empty lane the check makes itself, at a beat the model confirms is free.
    if (!i.model.addTrack("Drop lane")) return "Track creation failed";
    impl_->refresh();
    const int dropLane = static_cast<int>(i.model.tracks().size()) - 1;
    const double sourceLength = static_cast<double>(i.model.pattern(source)->length) / Workspace::ticksPerBeat;
    const auto freeBeat = i.model.nearestFreeSpan(dropLane, 8, sourceLength);
    if (!freeBeat) return "No free span for the drop fixture";
    juce::DragAndDropTarget::SourceDetails drop{
        juce::String(patternDragPrefix) + juce::String(source), playlist,
        juce::Point<int>{static_cast<int>(*freeBeat * i.canvas.beatWidth),
                         static_cast<int>(dropLane * i.canvas.laneHeight + i.canvas.laneHeight / 2)}};
    if (!canvas->isInterestedInDragSource(drop)) return "Playlist rejected a valid pattern drag";
    const auto droppedBefore = i.model.clipCount(dropLane);
    canvas->itemDropped(drop);
    if (i.model.clipCount(dropLane) != droppedBefore + 1) return "Pattern drop did not place a clip";
    if (i.model.activePattern() != source) return "Pattern drop did not select the source";
    juce::DragAndDropTarget::SourceDetails outside{
        juce::String(patternDragPrefix) + juce::String(source), playlist,
        juce::Point<int>{8, static_cast<int>((lanes + 3) * i.canvas.laneHeight)}};
    const auto beforeOutside = i.model.clipCount(dropLane);
    canvas->itemDropped(outside);
    if (i.model.clipCount(dropLane) != beforeOutside) return "Out-of-range drop mutated the playlist";
    juce::DragAndDropTarget::SourceDetails wrong{"not-a-pattern", playlist, {8, 8}};
    if (canvas->isInterestedInDragSource(wrong)) return "Playlist accepted an unrelated drag";
    juce::DragAndDropTarget::SourceDetails missing{
        juce::String(patternDragPrefix) + "99999", playlist, {8, 8}};
    if (canvas->isInterestedInDragSource(missing)) return "Playlist accepted a deleted source";

    // A lane never holds two clips at the same span: dropping onto an occupied span is
    // refused, so the renderer and hit-testing always have exactly one answer.
    {
        perform(ShellAction::demo);
        if (!i.model.addTrack("Collision lane")) return "Track creation failed";
        const auto lane = i.model.tracks().size() - 1;
        const int source2 = i.model.patterns().front().id;
        const int collisionLength = static_cast<int>(i.model.pattern(source2)->length) / Workspace::ticksPerBeat;
        if (!i.model.placePattern(static_cast<int>(lane), 0)) return "First placement failed";
        const auto count = i.model.tracks()[lane].clips.size();
        juce::DragAndDropTarget::SourceDetails overlap{
            juce::String(patternDragPrefix) + juce::String(source2), playlist,
            {static_cast<int>(i.canvas.beatWidth), static_cast<int>(lane * i.canvas.laneHeight + 8)}};
        canvas->itemDropped(overlap);
        if (i.model.tracks()[lane].clips.size() != count) return "A drop stacked a second clip on an occupied span";
        if (collisionLength < 1) return "Unexpected source length";
    }

    // A click (press and release without movement) selects the lane and creates nothing,
    // even in Draw/Paint: an accidental click must never leave a clip behind.
    for (const auto tool : {Canvas::Tool::draw, Canvas::Tool::paint}) {
        perform(ShellAction::demo);
        if (!i.model.addTrack("Click lane")) return "Track creation failed";
        const auto lane = i.model.tracks().size() - 1;
        impl_->refresh();
        const auto clicksBefore = i.model.tracks()[lane].clips.size();
        const auto point = juce::Point<float>{static_cast<float>(6 * i.canvas.beatWidth),
                                              static_cast<float>(lane * i.canvas.laneHeight + 8)};
        i.canvas.tool = tool;
        i.canvas.mouseDown(playlistEvent(i.canvas, point, juce::ModifierKeys::leftButtonModifier));
        i.canvas.mouseUp(playlistEvent(i.canvas, point, juce::ModifierKeys::leftButtonModifier));
        if (i.model.tracks()[lane].clips.size() != clicksBefore) return "A click created a clip";
        if (i.model.selectedTrack() != static_cast<int>(lane)) return "A click did not select the lane";
    }

    // Dragging a clip is grab-relative and works in every tool, including Paint (where
    // the old code swallowed the drag). Undo must show exactly one step for the move.
    {
        perform(ShellAction::demo);
        if (!i.model.addTrack("Drag lane")) return "Track creation failed";
        const auto lane = i.model.tracks().size() - 1;
        const int source3 = i.model.patterns().front().id; // Four beats.
        if (!i.model.selectPattern(source3)) return "Could not select the drag source";
        if (!i.model.placePattern(static_cast<int>(lane), 0)) return "Drag fixture placement failed";
        const int moving = i.model.selectedClip();
        const double length = i.model.clip(moving)->length;
        impl_->refresh();
        // Grab two beats into the clip and drag it four beats right: grab-relative means it
        // moves by four, not so that its left edge lands under the cursor.
        const auto grab = juce::Point<float>{static_cast<float>(2 * i.canvas.beatWidth),
                                             static_cast<float>(lane * i.canvas.laneHeight + 8)};
        const auto target = juce::Point<float>{grab.x + static_cast<float>(4 * i.canvas.beatWidth), grab.y};
        i.canvas.tool = Canvas::Tool::paint;
        i.canvas.mouseDown(playlistEvent(i.canvas, grab, juce::ModifierKeys::leftButtonModifier));
        i.canvas.mouseDrag(playlistEvent(i.canvas, target, juce::ModifierKeys::leftButtonModifier));
        i.canvas.mouseUp(playlistEvent(i.canvas, target, juce::ModifierKeys::leftButtonModifier));
        const auto* moved = i.model.clip(moving);
        if (moved == nullptr) return "Dragging in Paint mode withdrew the dragged clip";
        if (moved->length != length) return "Dragging the clip body trimmed it";
        if (std::abs(moved->beat - 4.0) > 1e-9) return "Clip drag was not grab-relative";
        perform(ShellAction::undo);
        if (i.model.clip(moving) == nullptr || i.model.clip(moving)->beat != 0.0)
            return "Clip drag was not one undoable step";

        // Dragging a clip onto its own neighbour is refused wholesale: it stays exactly
        // where it was instead of moving part-way, stacking, or vanishing.
        perform(ShellAction::demo);
        const auto& lane0 = i.model.tracks()[0].clips;
        const int refused = lane0.front().id;
        const double refusedBeat = lane0.front().beat;
        // Land one beat inside the next clip so the overlap is unambiguous.
        const double blockedAt = lane0[1].beat + 1;
        const double headingTo = blockedAt + 1; // Grab one beat into the clip.
        const auto from = juce::Point<float>{static_cast<float>(1 * i.canvas.beatWidth),
                                             static_cast<float>(i.canvas.laneHeight / 2)};
        const auto onto = juce::Point<float>{static_cast<float>(headingTo * i.canvas.beatWidth),
                                             static_cast<float>(i.canvas.laneHeight / 2)};
        i.canvas.tool = Canvas::Tool::select;
        i.canvas.mouseDown(playlistEvent(i.canvas, from, juce::ModifierKeys::leftButtonModifier));
        i.canvas.mouseDrag(playlistEvent(i.canvas, onto, juce::ModifierKeys::leftButtonModifier));
        i.canvas.mouseUp(playlistEvent(i.canvas, onto, juce::ModifierKeys::leftButtonModifier));
        if (i.model.clip(refused) == nullptr || i.model.clip(refused)->beat != refusedBeat
            || i.model.clipLane(refused) != 0
            || i.model.clipCount(0) != static_cast<int>(lane0.size()))
            return "A drag onto an occupied span moved the clip anyway";
    }
    perform(ShellAction::demo);
    return {};
}

juce::String WorkspaceView::runSmokeTest() {
    auto& i=*impl_;
    const auto clickIn=[](juce::Component& parent,const juce::String& id) {
        std::function<juce::Component*(juce::Component&)> find=[&](juce::Component& c)->juce::Component* {
            if(c.getComponentID()==id)return &c;
            for(int n=0;n<c.getNumChildComponents();++n)if(auto* found=find(*c.getChildComponent(n)))return found;
            return nullptr;
        };
        auto* button=dynamic_cast<juce::Button*>(find(parent));
        if(button==nullptr || !button->isEnabled() || !button->isVisible() || !button->onClick)return false;
        button->onClick();return true;
    };
    const auto click=[&](const char* id){return clickIn(*this,id);};
    if(i.model.tracks().size()!=4)return "Initial demo missing";
    if(findChildWithID("session-menu")!=nullptr||findChildWithID("main-menu")!=&i.menuBar)return "Folder button was not replaced by menu bar";
    if(i.getMenuBarNames()!=juce::StringArray{"File","Edit","View","Help"})return "Traditional menu names failed";
    const auto enabled=[](const juce::PopupMenu& menu,int command){for(juce::PopupMenu::MenuItemIterator item(menu);item.next();)if(item.getItem().itemID==command)return item.getItem().isEnabled;return false;};
    if(!enabled(i.getMenuForIndex(0,{}),Impl::newProject)||enabled(i.getMenuForIndex(0,{}),Impl::saveProject)||enabled(i.getMenuForIndex(1,{}),Impl::undoCommand)||enabled(i.getMenuForIndex(1,{}),Impl::deleteCommand))return "Menu availability regression";
    i.menuBar.showMenu(0);if(!juce::PopupMenu::dismissAllActiveMenus())return "Native File menu failed to open";i.menuBar.showMenu(-1);
    i.menuItemSelected(Impl::undoCommand,1);i.menuItemSelected(Impl::deleteCommand,1);
    i.menuItemSelected(0,0);i.menuItemSelected(Impl::saveProject,0);i.menuItemSelected(Impl::newProject,3);i.menuItemSelected(-1,9);
    if(i.model.canUndo()||i.model.tracks().size()!=4)return "Cancelled/disabled/wrong-menu choice changed data";
    const bool visible=i.showBrowser;i.menuItemSelected(Impl::browserCommand,2);if(i.showBrowser==visible)return "View menu dispatch failed";i.menuItemSelected(Impl::browserCommand,2);
    i.menuItemSelected(Impl::helpCommand,3);if(!i.helpOpen)return "Help menu dispatch failed";perform(ShellAction::help);grabKeyboardFocus();

    const auto left=i.patterns.cardBounds(0),right=i.patterns.cardBounds(1),next=i.patterns.cardBounds(2);
    if(left.isEmpty() || left.getY()!=right.getY() || left.intersects(right) || next.getX()!=left.getX() || next.getY()<=left.getBottom())return "Two-column pattern grid regression";
    const auto strip=i.channels[0]->createComponentSnapshot(i.channels[0]->getLocalBounds());
    for(int y:{20,strip.getHeight()-10})if(strip.getPixelAt(77,y).getRed()==strip.getPixelAt(77,y).getBlue())return "Full-height mixer tint regression";
    const auto initialWidth=i.canvas.clipBounds(i.model.tracks()[0].clips[0],0).getWidth();
    i.timeZoom.zoom(2,0.5);
    if(i.zoom!=2 || i.canvas.clipBounds(i.model.tracks()[0].clips[0],0).getWidth()<=initialWidth || i.lanes.getViewPositionX()==0)return "Playlist scrollbar zoom binding failed";
    i.canvas.panStart();const int oldPan=i.lanes.getViewPositionX();i.canvas.panBy(-20,0);if(i.lanes.getViewPositionX()<=oldPan)return "Playlist pan binding failed";
    for(double factor:{100.0,0.001,1.2}){
        i.verticalZoom.scale(factor);
        for(int n=0;n<i.headers.names.size();++n)if(i.headers.names[n]->getBottom()+8>i.headers.mute[n]->getY() || i.headers.names[n]->getBounds().intersects(i.headers.solo[n]->getBounds()) || i.headers.mute[n]->getBottom()>(n+1)*i.canvas.laneHeight-i.headers.scroll)return "Track-name / M-S spacing regression";
    }
    i.verticalZoom.reset();if(i.canvas.laneHeight!=72)return "Playlist vertical zoom reset failed";
    grabKeyboardFocus();if(!keyPressed(juce::KeyPress(juce::KeyPress::pageUpKey)) || i.zoom<=2)return "Playlist Page Up zoom failed";
    keyPressed(juce::KeyPress('4',juce::ModifierKeys::shiftModifier,0));
    if(i.zoom!=1 || i.model.canUndo() || i.model.selectedClip()!=0)return "View navigation mutated music/history";

    i.menuItemSelected(Impl::newProject,0);
    if(!i.model.canUndo())return "File menu New was not undoable";
    i.menuItemSelected(Impl::undoCommand,1);if(i.model.tracks().size()!=4)return "Edit menu undo failed";i.menuItemSelected(Impl::redoCommand,1);
    if(!i.model.tracks().empty() || i.addClip.isEnabled() || i.remove.isEnabled())return "Empty session controls failed";
    if(!click("add-track") || !click("add-clip") || i.model.tracks().size()!=1 || i.model.selectedClip()==0)return "Native add controls failed";
    if(!click("duplicate") || i.model.tracks()[0].clips.size()!=2 || !click("remove") || i.model.tracks()[0].clips.size()!=1)return "Clip controls failed";
    i.model.selectClip(i.model.tracks()[0].clips[0].id);i.refresh();i.menuItemSelected(Impl::duplicateCommand,1);
    if(i.model.tracks()[0].clips.size()!=2)return "Edit menu duplicate failed";
    i.menuItemSelected(Impl::deleteCommand,1);if(i.model.tracks()[0].clips.size()!=1)return "Edit menu delete failed";
    i.headers.names[0]->showEditor();
    auto* nameEditor=i.headers.names[0]->getCurrentTextEditor();
    if(nameEditor==nullptr)return "Inline track editor missing";
    nameEditor->setText("Renamed",false); i.headers.names[0]->hideEditor(false);
    if(i.model.tracks()[0].name!="Renamed")return "Inline track rename failed";
    i.tempo.setText("0",false); i.tempo.onReturnKey(); if(i.model.bpm()!=120)return "Invalid tempo accepted";
    i.tempo.setText("96",false); i.tempo.onReturnKey(); if(i.model.bpm()!=96)return "Tempo edit failed";
    i.headers.mute[0]->onClick(); i.headers.solo[0]->onClick();
    if(!i.model.tracks()[0].muted || !i.model.tracks()[0].solo)return "Track mute/solo failed";
    i.channels[0]->level.setValue(-12,juce::sendNotificationSync);
    if(i.model.tracks()[0].level!=-12)return "Mixer level control failed";
    i.channels[0]->pan.setValue(-0.25,juce::sendNotificationSync);if(i.model.tracks()[0].pan!=-0.25)return "Mixer pan binding failed";
    juce::Label* levelText=nullptr;
    for(int n=0;n<i.channels[0]->level.getNumChildComponents();++n)
        if(auto* candidate=dynamic_cast<juce::Label*>(i.channels[0]->level.getChildComponent(n)))levelText=candidate;
    if(levelText==nullptr)return "Editable mixer level field missing";
    if(levelText->findColour(juce::Label::outlineColourId)!=juce::Colours::transparentBlack || levelText->getFont().getHeight()!=14 || levelText->findColour(juce::TextEditor::highlightColourId)!=ui::selected)return "Cached mixer textbox theme drifted";
    levelText->showEditor();
    if(levelText->getCurrentTextEditor()==nullptr)return "Mixer level text editor missing";
    levelText->getCurrentTextEditor()->setText("-9.5 dB",false); levelText->hideEditor(false);
    if(std::abs(i.model.tracks()[0].level+9.5)>0.001)return "Mixer dB text entry failed";
    for(const double value:{-60.0,6.0}) { i.channels[0]->level.setValue(value,juce::sendNotificationSync); if(i.model.tracks()[0].level!=value)return "Mixer level boundary failed"; }
    i.channels[0]->level.setValue(-12,juce::sendNotificationSync);
    i.channels[0]->mute.onClick(); i.channels[0]->solo.onClick();
    if(i.model.tracks()[0].muted || i.model.tracks()[0].solo)return "Mixer mute/solo failed";
    i.snap.setSelectedId(1,juce::sendNotificationSync); if(i.model.grid!=4)return "Snap control failed";
    const auto oldRoot=i.browser.rootDirectory();
    const auto root=juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("simplicity-browser-test",{},false);
    if(root.createDirectory().failed() || !root.getChildFile("Kick One.WAV").replaceWithText("fixture") || !root.getChildFile("lead.mid").replaceWithText("fixture") || !root.getChildFile("notes.txt").replaceWithText("fixture") || root.getChildFile("Drums").createDirectory().failed())return "Browser fixture creation failed";
    const auto waitBrowser=[&]{for(int n=0;n<500 && i.browser.isScanning();++n)juce::Thread::sleep(10);return !i.browser.isScanning();};
    if(!i.browser.setRootDirectory(root) || !waitBrowser() || i.browser.visibleFileCount()!=4)return "Asynchronous filesystem listing failed";
    i.browser.setCategory(2);if(!waitBrowser() || i.browser.visibleFileCount()!=2 || !i.browser.acceptsFile(root.getChildFile("Kick One.WAV")) || i.browser.acceptsFile(root.getChildFile("lead.mid")))return "Audio file filter failed";
    i.browser.setCategory(3);if(!waitBrowser() || i.browser.visibleFileCount()!=2 || !i.browser.acceptsFile(root.getChildFile("lead.mid")))return "MIDI file filter failed";
    i.browser.setCategory(1);i.browser.setQuery(" kIcK ONE ");if(!waitBrowser() || i.browser.visibleFileCount()!=2)return "Case-insensitive filename filter failed";
    i.browser.setQuery("nonexistent");if(!waitBrowser() || i.browser.visibleFileCount()!=1)return "Filtered folders must stay navigable";
    if(i.browser.setRootDirectory(root.getChildFile("missing")) || i.browser.rootDirectory()!=root)return "Invalid browser root accepted";
    i.browser.search.grabKeyboardFocus();
    if(keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)) || i.model.playing() || keyPressed(juce::KeyPress('B')))return "Search shortcut isolation failed";
    grabKeyboardFocus();i.browser.setQuery({});i.browser.setRootDirectory(oldRoot);root.deleteRecursively();
    if(keyPressed(juce::KeyPress('I')) || findChildWithID("inspector")!=nullptr)return "Removed inspector is still reachable";
    if(!keyPressed(juce::KeyPress(juce::KeyPress::F8Key,juce::ModifierKeys::altModifier,0)) || i.showBrowser || !keyPressed(juce::KeyPress(juce::KeyPress::F8Key,juce::ModifierKeys::altModifier,0)) || !i.showBrowser)return "Browser shortcut failed";
    if(!keyPressed(juce::KeyPress('B')) || i.canvas.tool!=Canvas::Tool::paint || !keyPressed(juce::KeyPress('P')) || i.canvas.tool!=Canvas::Tool::draw)return "Contextual tool shortcuts failed";
    perform(ShellAction::mixer);if(i.mixerView.isVisible())return "Mixer hide failed";perform(ShellAction::mixer);
    if(!keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)) || !i.model.playing())return "Visual play failed";
    if(!keyPressed(juce::KeyPress(juce::KeyPress::spaceKey,juce::ModifierKeys::ctrlModifier,0)) || i.model.playing())return "Visual pause failed";
    if(!keyPressed(juce::KeyPress('L')) || !i.model.patternMode)return "PAT/SONG shortcut failed";
    keyPressed(juce::KeyPress('L'));
    perform(ShellAction::stop);perform(ShellAction::undo);perform(ShellAction::redo);perform(ShellAction::help);
    if(!i.helpPanel.isVisible())return "Help failed";
    if(!keyPressed(juce::KeyPress(juce::KeyPress::escapeKey)) || i.helpPanel.isVisible())return "Help Escape failed";
    for(const auto size:{juce::Point<int>{1080,640},juce::Point<int>{1080,700},juce::Point<int>{1440,900},juce::Point<int>{1920,1080}}){
        setSize(size.x,size.y);
        if(i.toolbarArea.getHeight()!=62 || i.lanes.getWidth()<300 || i.lanes.getHeight()<100 || i.patterns.getRight()!=getWidth() || i.patterns.getX()<i.lanes.getRight() || i.addTrack.getBounds().intersects(i.zoomOut.getBounds()) || i.tool.getBounds().intersects(i.zoomOut.getBounds()) || i.snap.getRight()>i.browserToggle.getX())return "Responsive dock layout failed";
        if(i.menuBar.getY()!=0||i.menuBar.getHeight()!=24||i.toolbarArea.getY()!=24||std::abs((i.stop.getX()+i.record.getRight())/2.0-getWidth()/2.0)>0.5||i.record.isEnabled())return "Menu/centred transport geometry regression";
        const std::vector<juce::Component*> controls{&i.title,&i.undo,&i.redo,&i.mode,&i.tempo,&i.stop,&i.play,&i.record,&i.loop,&i.position,&i.snap,&i.browserToggle,&i.mixerToggle,&i.help};
        for(std::size_t a=0;a<controls.size();++a){if(!i.toolbarArea.contains(controls[a]->getBounds()))return "Transport control escaped toolbar";for(std::size_t b=a+1;b<controls.size();++b)if(controls[a]->getBounds().intersects(controls[b]->getBounds()))return "Transport controls overlap";}
        if(!createComponentSnapshot(getLocalBounds()).isValid())return "Component render failed";
    }
    // Track cap/scrolling and undo remain independent of filesystem discovery.
    perform(ShellAction::newSession);
    for(int n=0;n<Workspace::maxTracks;++n)if(!click("add-track"))return "Track creation failed";
    if(i.addTrack.isEnabled() || i.model.tracks().size()!=Workspace::maxTracks)return "Track limit not respected";
    i.lanes.setViewPosition(0,23*rowHeight);if(i.lanes.getViewPositionY()==0 || i.headers.scroll==0)return "Playlist/header scroll synchronization failed";
    perform(ShellAction::remove);if(i.model.tracks().size()!=23)return "Track deletion failed";
    perform(ShellAction::undo);if(i.model.tracks().size()!=24)return "Track undo failed";
    perform(ShellAction::demo);
    // Every demo lane is packed, so a drag there is legitimately refused. Build the drag
    // fixture in an empty lane instead: the gesture must move the clip by the pointer's
    // delta (grab-relative) as one undo step, and be refused over an occupied span.
    if(!i.model.addTrack("Drag"))return "Track creation failed";
    const int dragRow=static_cast<int>(i.model.tracks().size())-1;
    if(!i.model.selectPattern(i.model.patterns().front().id))return "Drag source selection failed";
    if(!i.model.placePattern(dragRow,0))return "Drag fixture placement failed";
    const int dragId=i.model.selectedClip();
    impl_->refresh();
    const auto down=i.canvas.clipBounds(*i.model.clip(dragId),dragRow).getCentre();
    auto eventAt=[&i,down](juce::Point<float> point) {
        return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),point,juce::ModifierKeys::leftButtonModifier,1.0F,0,0,0,0,&i.canvas,&i.canvas,juce::Time::getCurrentTime(),down,juce::Time::getCurrentTime(),1,true);
    };
    const double grab=i.model.clip(dragId)->beat;
    const double moved=grab+4; // Legal: this lane is otherwise empty.
    const auto destination=down.translated(static_cast<float>((moved-grab)*i.canvas.beatWidth),0);
    i.canvas.mouseDown(eventAt(down)); i.canvas.mouseDrag(eventAt(destination)); i.canvas.mouseUp(eventAt(destination));
    if(const auto* c=i.model.clip(dragId)) {
        if(std::abs(c->beat-moved)>1e-9)return "Clip drag binding failed";
    } else return "Clip drag withdrew the clip";
    if(i.model.selectedClip()!=dragId)return "Clip drag lost the selection";
    perform(ShellAction::undo);
    if(i.model.clip(dragId)==nullptr || i.model.clip(dragId)->beat!=grab)return "Clip drag undo failed";
    // A drag onto an occupied span is refused wholesale: the clip stays where it was.
    perform(ShellAction::demo);
    const auto packed=i.model.tracks()[0].clips.front();
    const auto packedDown=i.canvas.clipBounds(packed,0).getCentre();
    const auto onto=packedDown.translated(static_cast<float>(8*i.canvas.beatWidth),0);
    i.canvas.mouseDown(eventAt(packedDown)); i.canvas.mouseDrag(eventAt(onto)); i.canvas.mouseUp(eventAt(onto));
    if(i.model.clip(packed.id)==nullptr || i.model.clip(packed.id)->beat!=packed.beat)return "Clip drag stacked onto a neighbour";
    perform(ShellAction::newSession);click("add-track");
    if(!click("new-pattern") || i.model.patterns().size()!=1)return "Pattern picker create failed";
    const int shared=i.model.activePattern();
    if(!i.editor.editCell(0,0) || i.model.pattern(shared)->notes.size()!=1 || !click("add-clip"))return "Step editor/placement binding failed";
    if(!click("duplicate") || !click("unique-pattern") || i.model.activePattern()==shared || i.model.patterns().size()!=2)return "Make-unique binding failed";
    const int isolated=i.model.activePattern();
    if(!i.editor.editCell(0,0) || !i.model.pattern(i.model.activePattern())->notes.empty() || i.model.pattern(shared)->notes.size()!=1)return "Shared-source isolation failed";
    if(!click("clone-pattern") || !click("delete-pattern") || i.model.patterns().size()!=2)return "Unused source clone/delete failed";
    i.model.selectPattern(isolated);i.refresh();
    grabKeyboardFocus();if(!keyPressed(juce::KeyPress(juce::KeyPress::F7Key)) || !i.editor.piano || i.dock!=2)return "Piano shortcut failed";
    i.editor.basePitch=48;const auto r=i.editor.gridBounds();const float cell=static_cast<float>(r.getWidth())/16;
    const juce::Point<float> noteStart{static_cast<float>(r.getX())+cell*0.5F,static_cast<float>(r.getY()+r.getHeight()/24)};
    const auto editorEvent=[&](juce::Point<float> point,int mods){return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(),point,juce::ModifierKeys(mods),1.0F,0,0,0,0,&i.editor,&i.editor,juce::Time::getCurrentTime(),noteStart,juce::Time::getCurrentTime(),1,true);};
    i.editor.mouseDown(editorEvent(noteStart,juce::ModifierKeys::leftButtonModifier));i.editor.mouseUp(editorEvent(noteStart.translated(2*cell,0),juce::ModifierKeys::leftButtonModifier));
    const auto* edited=i.model.pattern(i.model.activePattern());if(edited->notes.size()!=1 || edited->notes[0].length!=72)return "Piano drag duration failed";
    i.editor.mouseDown(editorEvent(noteStart,juce::ModifierKeys::leftButtonModifier));i.editor.mouseUp(editorEvent(noteStart.translated(3*cell,0),juce::ModifierKeys::leftButtonModifier));
    if(i.model.pattern(i.model.activePattern())->notes[0].length!=96)return "Piano note resize failed";
    i.editor.mouseDown(editorEvent(noteStart.translated(cell,0),juce::ModifierKeys::rightButtonModifier));i.editor.mouseUp(editorEvent(noteStart,juce::ModifierKeys::rightButtonModifier));
    if(!i.model.pattern(i.model.activePattern())->notes.empty())return "Piano sustained-note erasure failed";
    i.editor.zoomHorizontal(2);i.editor.zoomVertical(2);
    if(i.editor.horizontalSpan()!=0.5 || i.editor.visibleRows()!=6)return "Piano two-axis zoom failed";
    const auto zoomGrid=i.editor.gridBounds();const float zoomCell=static_cast<float>(zoomGrid.getWidth())/8;
    const juce::Point<float> zoomStart{static_cast<float>(zoomGrid.getX())+zoomCell*0.5F,static_cast<float>(zoomGrid.getY()+zoomGrid.getHeight()/12)};
    i.editor.mouseDown(editorEvent(zoomStart,juce::ModifierKeys::leftButtonModifier));i.editor.mouseUp(editorEvent(zoomStart.translated(zoomCell,0),juce::ModifierKeys::leftButtonModifier));
    const auto& zoomNotes=i.model.pattern(i.model.activePattern())->notes;
    if(zoomNotes.size()!=1 || zoomNotes[0].tick!=96 || zoomNotes[0].length!=48)return "Zoomed piano coordinate transform failed";
    i.editor.mouseDown(editorEvent(zoomStart,juce::ModifierKeys::rightButtonModifier));i.editor.mouseUp(editorEvent(zoomStart,juce::ModifierKeys::rightButtonModifier));
    i.editor.zoomHorizontal(0.001);i.editor.zoomVertical(0.5);
    if(i.editor.horizontalSpan()!=1 || i.editor.visibleRows()!=12 || !i.model.undo() || i.model.pattern(i.model.activePattern())->notes.size()!=1)return "Piano zoom consumed an undo step";
    i.model.redo();
    if(keyPressed(juce::KeyPress('B')))return "Piano must not change playlist tools";
    grabKeyboardFocus();if(!keyPressed(juce::KeyPress(juce::KeyPress::F6Key)) || i.editor.piano)return "Rack shortcut failed";
    grabKeyboardFocus();keyPressed(juce::KeyPress(juce::KeyPress::F4Key));
    if(i.model.patterns().size()!=3)return "F4 pattern creation failed";
    // Inline source editor must retain normal text shortcuts.
    if(keyPressed(juce::KeyPress('L')))return "Pattern rename shortcut isolation failed";
    i.patterns.endRename();grabKeyboardFocus();perform(ShellAction::demo);i.dock=0;
    perform(ShellAction::demo); i.snap.setSelectedId(3,juce::sendNotificationSync); i.zoom=1; setSize(1440,900); i.refresh();
    return {};
}
} // namespace simplicity
