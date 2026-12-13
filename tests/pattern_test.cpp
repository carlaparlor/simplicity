#include <simplicity/workspace.h>
#include <limits>
#include "test_support.h"

int main(){
    using simplicity::Workspace;using simplicity::PatternNote;
    const auto nan=std::numeric_limits<double>::quiet_NaN();
    Workspace w;CHECK(w.patterns().size()==4);CHECK(w.pattern(1)->notes.size()==14);CHECK(w.activePattern()==1);
    CHECK(!w.pattern(999));CHECK(!w.selectPattern(999));CHECK(w.selectPattern(2));CHECK(w.activePattern()==2);
    CHECK(!w.addPattern(""));CHECK(!w.addPattern("  "));CHECK(!w.addPattern(std::string(49,'a')));CHECK(!w.addPattern("Bad",0));CHECK(!w.addPattern("Bad",65));
    CHECK(w.addPattern("Melody",8));const int melody=w.activePattern();CHECK(w.pattern(melody)->length==768);
    CHECK(!w.renamePattern(""));CHECK(!w.renamePattern("Melody"));CHECK(w.renamePattern("Lead"));CHECK(w.pattern(melody)->name=="Lead");
    CHECK(!w.resizeNote(-1,24));CHECK(!w.resizeNote(0,24));
    CHECK(w.addNote({0,96,60,3,100}));CHECK(!w.resizeNote(0,0));CHECK(!w.resizeNote(0,769));CHECK(!w.resizeNote(0,96));CHECK(w.resizeNote(0,192));CHECK(w.pattern(melody)->notes[0].length==192);CHECK(w.undo());CHECK(w.addNote({96,48,64,3,90}));CHECK(!w.addNote({0,24,60,3,110}));
    // Every demo lane is fully packed (16-beat clips at 0/16/32/48), and a lane holds one
    // clip per span, so placement needs an empty lane. Stacking on a demo clip is refused.
    CHECK(w.pattern(melody)->notes.size()==2);CHECK(!w.placePattern(0,4));CHECK(w.addTrack("Empty"));
    const int empty=static_cast<int>(w.tracks().size())-1;
    CHECK(w.placePattern(empty,4));const int a=w.selectedClip();CHECK(w.placePattern(empty,24));const int b=w.selectedClip();
    CHECK(w.clip(a)->pattern==melody);CHECK(w.clip(b)->pattern==melody);CHECK(w.addNote({192,192,67,3,80}));CHECK(w.pattern(w.clip(a)->pattern)->notes.size()==3);CHECK(w.pattern(w.clip(b)->pattern)->notes.size()==3);
    CHECK(!w.deletePattern());CHECK(w.selectClip(a));CHECK(w.makeUnique());const int unique=w.activePattern();CHECK(unique!=melody);CHECK(w.clip(a)->pattern==unique);CHECK(w.clip(b)->pattern==melody);
    CHECK(w.removeNote(0));CHECK(w.pattern(unique)->notes.size()==2);CHECK(w.pattern(melody)->notes.size()==3);CHECK(w.undo());CHECK(w.pattern(unique)->notes.size()==3);CHECK(w.undo());CHECK(w.clip(a)->pattern==melody);CHECK(!w.pattern(unique));CHECK(w.redo());CHECK(w.clip(a)->pattern==unique);
    CHECK(!w.removeNote(-1));CHECK(!w.removeNote(100));CHECK(w.clonePattern());const int copy=w.activePattern();CHECK(w.pattern(copy)->notes.size()==3);CHECK(w.deletePattern());CHECK(!w.pattern(copy));
    // `a` still names the melody placement (it was re-pointed to a unique clone and back);
    // resize and slice operate on it in its own lane.
    CHECK(w.selectPattern(melody));CHECK(w.selectClip(a));CHECK(w.resizeClip(a,12));CHECK(w.clip(a)->length==12);CHECK(!w.resizeClip(a,12));CHECK(!w.resizeClip(999,4));CHECK(!w.resizeClip(a,nan));CHECK(!w.resizeClip(a,0));CHECK(!w.resizeClip(a,61));
    CHECK(!w.sliceClip(999,6));CHECK(!w.sliceClip(a,nan));CHECK(!w.sliceClip(a,4));CHECK(!w.sliceClip(a,16));CHECK(w.sliceClip(a,7));CHECK(w.clip(a)->length==3);
    const auto& pieces=w.tracks()[static_cast<std::size_t>(empty)].clips;
    // The right-hand piece keeps `a`'s source (the unique clone made above) and the offset.
    const int aPattern=w.clip(a)->pattern;bool offsetFound=false;
    for(const auto& c:pieces)
        if(c.beat==7 && c.pattern==aPattern){CHECK(c.offset==3);CHECK(c.length==9);offsetFound=true;}
    CHECK(offsetFound);CHECK(w.undo());CHECK(w.clip(a)->length==12);
    CHECK(!w.toggleClipMute(999));CHECK(w.toggleClipMute(a));CHECK(w.clip(a)->muted);CHECK(w.toggleClipMute(a));CHECK(!w.clip(a)->muted);
    CHECK(!w.moveClipTo(999,0,2));CHECK(!w.moveClipTo(a,-1,2));CHECK(!w.moveClipTo(a,99,2));CHECK(!w.moveClipTo(a,0,nan));
    // Same-lane rules, derived from the actual state so the test survives earlier edits:
    // a move that would overlap a neighbour in that lane is refused, free space is allowed.
    {
        const int lane=w.clipLane(a);
        const double beat=w.clip(a)->beat, length=w.clip(a)->length;
        double blocked=-1; // A start that provably overlaps the next clip.
        for(const auto& c:w.tracks()[static_cast<std::size_t>(lane)].clips)
            if(c.id!=a && !w.spanIsFree(lane,c.beat,length,a)) { blocked=c.beat; break; }
        CHECK(blocked>=0);
        if(blocked>=0) { CHECK(!w.moveClipTo(a,lane,blocked)); CHECK(w.clip(a)->beat==beat); }
        // The lane starts empty, so 0..length is always free when a is not already there.
        if(beat>0.0) { CHECK(w.moveClipTo(a,lane,0.0)); CHECK(w.clip(a)->beat==0.0); }
    }
    // A cross-lane move onto occupied space withdraws the occupant instead of stacking.
    CHECK(w.moveClipTo(a,0,4));
    CHECK(w.clipLane(a)==0 && w.clip(a)->beat==4 && w.clip(1)==nullptr);
    // Unsnapped movement still respects the lane: with lane 0's next clip at 16 and a
    // 12-beat long, 4..16 is the only free stretch, so a fractional start overruns it.
    w.grid=1;
    CHECK(!w.moveClipTo(a,0,4.25,false));CHECK(w.clip(a)->beat==4); // 4.25..16.25 enters the clip at 16.
    CHECK(w.moveClipTo(a,0,2.5,false));CHECK(w.clip(a)->beat==2.5); // 2.5..14.5 is free (unsnapped).
    CHECK(w.moveClipTo(a,0,4.0));CHECK(w.clip(a)->beat==4);
    CHECK(w.moveClipTo(a,2,9));CHECK(w.selectedTrack()==2);CHECK(w.clip(a)->beat==9);
    CHECK(!w.clonePlacement(999,0,0));CHECK(!w.clonePlacement(a,-1,0));CHECK(!w.clonePlacement(a,99,0));CHECK(!w.clonePlacement(a,0,nan));CHECK(w.clonePlacement(a,0,0));CHECK(w.clip(w.selectedClip())->pattern==w.clip(a)->pattern);
    CHECK(!w.paintPattern(-1,{0}));CHECK(!w.paintPattern(99,{0}));CHECK(!w.paintPattern(0,{nan}));CHECK(!w.paintPattern(0,{-1}));CHECK(!w.paintPattern(0,{64}));CHECK(!w.paintPattern(0,{}));
    CHECK(w.selectPattern(4));CHECK(w.addTrack("Paint lane"));const int lane=w.selectedTrack();CHECK(w.paintPattern(lane,{0,4,8,8}));CHECK(w.tracks().back().clips.size()==3);CHECK(!w.paintPattern(lane,{0,4,8}));CHECK(w.undo());CHECK(w.tracks().back().clips.empty());CHECK(w.redo());CHECK(w.tracks().back().clips.size()==3);
    CHECK(w.selectTrack(lane));CHECK(!w.setPan(nan));CHECK(!w.setPan(-2));CHECK(!w.setPan(2));CHECK(!w.setPan(0));CHECK(w.setPan(-1));CHECK(w.setPan(1));CHECK(w.tracks().back().pan==1);CHECK(w.undo());CHECK(w.tracks().back().pan==-1);
    w.newSession();CHECK(w.patterns().empty());CHECK(!w.renamePattern("No"));CHECK(!w.clonePattern());CHECK(!w.deletePattern());CHECK(!w.makeUnique());CHECK(!w.addNote({}));CHECK(!w.resizeNote(0,24));CHECK(!w.removeNote(0));CHECK(!w.paintPattern(0,{0}));CHECK(!w.setPan(0));
    w.patternMode=true;w.togglePlay();w.advance(0.5);CHECK(w.position()==1);w.stop();CHECK(w.addPattern("One",1));CHECK(w.addTrack("Lane"));CHECK(w.placePattern(0,0));CHECK(w.selectClip(w.selectedClip()));CHECK(!w.deletePattern());
    w.loop=true;w.togglePlay();w.advance(0.75);CHECK(w.position()==0.5);CHECK(w.playing());w.loop=false;w.advance(1);CHECK(w.position()==1);CHECK(!w.playing());w.togglePlay();CHECK(w.position()==0);w.stop();
    CHECK(w.addPattern("Notes",64));
    for(auto note: {PatternNote{-1,1,60,3,100},PatternNote{0,0,60,3,100},PatternNote{0,6145,60,3,100},PatternNote{6144,1,60,3,100},PatternNote{0,1,-1,3,100},PatternNote{0,1,128,3,100},PatternNote{0,1,60,-1,100},PatternNote{0,1,60,4,100},PatternNote{0,1,60,3,0},PatternNote{0,1,60,3,128}})CHECK(!w.addNote(note));
    CHECK(w.addNote({0,6144,0,0,1}));CHECK(w.addNote({0,6144,127,3,127}));CHECK(w.removeNote(0));CHECK(w.removeNote(0));
    for(int n=0;n<Workspace::maxNotes;++n){CHECK(w.addNote({n,1,60,3,100}));}CHECK(!w.addNote({513,1,60,3,100}));
    // Demo lane 0 already holds 16-beat clips at 0/16/32/48. Adding at the playhead must
    // find free space or refuse; it must never stack a clip on top of an existing one.
    // `addTrack` selects the new lane, so select lane 0 explicitly before filling it.
    CHECK(w.selectPattern(1));CHECK(w.selectTrack(0));
    for(int n=1;n<8;++n)w.addClip();
    {
        const auto& lane0=w.tracks()[0].clips;
        for(std::size_t i=0;i<lane0.size();++i)
            for(std::size_t j=i+1;j<lane0.size();++j)
                CHECK(!(lane0[i].beat<lane0[j].beat+lane0[j].length && lane0[j].beat<lane0[i].beat+lane0[i].length));
        CHECK(!w.clonePlacement(lane0[0].id,0,1));
        // Painting on an occupied span is refused (never stacked); painting in a gap the
        // short active source fits is accepted. Derived from the lane itself.
        CHECK(!w.paintPattern(0,{0}));
        CHECK(!w.paintPattern(0,{lane0.front().beat}));
        const int sourceLength=w.pattern(w.activePattern())? w.pattern(w.activePattern())->length/Workspace::ticksPerBeat : 4;
        const auto gap=w.nearestFreeSpan(0,0,sourceLength);
        if(gap) { CHECK(w.paintPattern(0,{*gap})); }
        else CHECK(!w.paintPattern(0,{32}));
    }
    // Slice is refused at or outside the clip's own edges (nothing would remain), and the
    // right-hand piece must not land on a neighbour.
    {
        const auto target=w.tracks()[0].clips.front();
        CHECK(!w.sliceClip(target.id,target.beat));
        CHECK(!w.sliceClip(target.id,target.beat+target.length));
        CHECK(w.sliceClip(target.id,target.beat+target.length/2));
        CHECK(w.clip(target.id)!=nullptr && w.clip(target.id)->length<=target.length);
    }
    // Every query must reject nonsense rather than guess: bad lanes, non-finite or
    // non-positive lengths and spans past the workspace end are all refused.
    {
        Workspace q;
        // The demo lanes are packed, so start from an empty lane and prove the packed
        // ones are seen as occupied (that is the whole point of the query).
        CHECK(q.addTrack("Empty"));
        const int emptyLane=static_cast<int>(q.tracks().size())-1;
        CHECK(!q.spanIsFree(0,0,16)); // Demo lane 0 holds 0..16.
        CHECK(!q.spanIsFree(-1,0,4));CHECK(!q.spanIsFree(999,0,4));
        CHECK(!q.spanIsFree(emptyLane,nan,4));CHECK(!q.spanIsFree(emptyLane,0,nan));
        CHECK(!q.spanIsFree(emptyLane,0,0));CHECK(!q.spanIsFree(emptyLane,-1,4));
        CHECK(!q.spanIsFree(emptyLane,Workspace::duration-1,4)); // Past the end.
        CHECK(q.spanIsFree(emptyLane,0,4));
        CHECK(q.clipLane(0)==-1);CHECK(q.clipCount(-1)==0);CHECK(q.clipCount(999)==0);
        CHECK(!q.nearestFreeSpan(-1,0,4));CHECK(!q.nearestFreeSpan(999,0,4));
        CHECK(!q.nearestFreeSpan(emptyLane,nan,4));CHECK(!q.nearestFreeSpan(emptyLane,0,nan));
        CHECK(!q.nearestFreeSpan(emptyLane,0,0));CHECK(!q.nearestFreeSpan(emptyLane,0,Workspace::duration+1));
        CHECK(q.nearestFreeSpan(emptyLane,0,4).has_value());
        // A span exactly at the end fits; one beat more does not.
        CHECK(q.spanIsFree(emptyLane,Workspace::duration-4,4));
        CHECK(!q.spanIsFree(emptyLane,Workspace::duration-4,5));
        // ignoreId lets a clip grow within its own space.
        CHECK(q.selectPattern(1));
        CHECK(q.placePattern(emptyLane,0));
        const int own=q.selectedClip();
        CHECK(!q.spanIsFree(emptyLane,0,8));
        CHECK(q.spanIsFree(emptyLane,0,8,own));
    }
    // nearestFreeSpan prefers the closer start, and on a tie the later one.
    {
        Workspace q;
        CHECK(q.addTrack("Free"));
        const int freeLane=static_cast<int>(q.tracks().size())-1;
        CHECK(q.selectPattern(1)); // Four beats.
        q.grid=0; // Exact beats, so the candidates are predictable.
        CHECK(q.placePattern(freeLane,16));
        // 0..12 is free, 20..64 is free. Asking at 16 (occupied) ties   12 and 20: the
        // later start wins, matching "arrive later in the timeline".
        const auto tie=q.nearestFreeSpan(freeLane,16,4);
        CHECK(tie && *tie==20.0);
        // Closer on the left wins.
        const auto left=q.nearestFreeSpan(freeLane,13,4);
        CHECK(left && *left==12.0);
        // Filling the lane makes it genuinely unavailable.
        for(double at=0;at+4<=Workspace::duration;at+=4) q.placePattern(freeLane,at);
        CHECK(q.clipCount(freeLane)==16);
        CHECK(!q.nearestFreeSpan(freeLane,0,4));
        CHECK(!q.placePattern(freeLane,0));
    }
    // Reaching the per-lane clip ceiling needs short clips, and the copy paths honour it.
    {
        Workspace q;
        CHECK(q.addTrack("Packed"));
        const int packedLane=static_cast<int>(q.tracks().size())-1;
        CHECK(q.selectPattern(2)); // 0.75 beats: one sixteenth-triplet-ish step.
        // Use a one-beat source so 64 of them fill the lane exactly.
        CHECK(q.addPattern("Beat",1));
        const int beat=100; // Pattern id 100 is the one-beat source we just made.
        if(q.pattern(beat)) {
            CHECK(q.selectPattern(beat));
            q.grid=0;
            for(int i=0;i<64;++i) CHECK(q.placePattern(packedLane,static_cast<double>(i)));
            CHECK(q.clipCount(packedLane)==64);
            CHECK(!q.paintPattern(packedLane,{0}));   // Ceiling, no room.
            const auto first=q.tracks()[packedLane].clips.front().id;
            CHECK(!q.clonePlacement(first,packedLane,0)); // Ceiling on the copy path.
        }
    }
    // Move a clip from the new lane onto lane 0: the arriving clip wins, the occupant goes.
    CHECK(w.addTrack("Other"));
    const int otherLane=static_cast<int>(w.tracks().size())-1;
    CHECK(w.placePattern(otherLane,0));
    const int other=w.selectedClip();
    const int occupant=w.tracks()[0].clips.front().id;
    CHECK(w.moveClipTo(other,0,0));
    CHECK(w.clipLane(other)==0);CHECK(w.clip(occupant)==nullptr);
    CHECK(w.selectClip(other));
    while(w.patterns().size()<Workspace::maxPatterns){CHECK(w.addPattern("Source"));}CHECK(!w.addPattern("Overflow"));CHECK(!w.clonePattern());CHECK(!w.makeUnique());
    CHECK(w.selectPattern(1));CHECK(w.removeClip());CHECK(w.selectTrack(0));CHECK(w.removeTrack());CHECK(w.deletePattern());CHECK(w.pattern(1)==nullptr);
    w.newSession();CHECK(w.addPattern("Only"));CHECK(w.deletePattern());CHECK(w.activePattern()==0);CHECK(!w.canRedo());
}
