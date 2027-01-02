#pragma once

#include "AudioClip.hpp"
#include "AutomationLane.hpp"
#include "AutomationRecorder.hpp"
#include "MidiClip.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aura::ui {

    // Things the timeline remembers between frames. UiMain.cpp owns one of these.
    struct TimelineState {
        enum class Drag : std::uint8_t { None, Ruler, VScroll, HScroll, ClipMove, ClipTrimStart, ClipTrimEnd, FadeIn, FadeOut,
                          Region, LoopStart, LoopEnd, LaneResize, AutoPoint, AutoItem, VScrollBus, PaneSplit };

        float pxPerBeat{20.0f};   // horizontal zoom: width of one beat in pixels
        float scrollX{0.0f};      // pixels scrolled to the right
        float scrollY{0.0f};      // pixels scrolled down
        float targetScrollX{0.0f};// where scrollX is gliding to
        float targetScrollY{0.0f};// where scrollY is gliding to
        // The pane under the tracks that holds the return buses and the master (it scrolls on its own).
        float scrollYb{0.0f};
        float targetScrollYb{0.0f};
        // Share of the room (0.1 .. 0.9) the user dragged the bus pane to; 0 = automatic. Not saved with the project.
        float busPaneFrac{0.0f};
        Drag drag{Drag::None};    // what the mouse is currently dragging
        float grabOffset{0.0f};   // where on the scrollbar handle the mouse grabbed it

        // Dragging the bottom edge of a track header to change its lane height (Drag::LaneResize).
        int resizeTrack{-1};
        float resizeStartY{0.0f};
        float resizeStartH{0.0f};
        bool laneResizeCursor{false};   // the mouse is on such an edge (or dragging it): UiMain shows the up-down cursor

        // Dragging a point of an automation lane (Drag::AutoPoint). The lanes are copied at the press, changed in
        // autoWork while the mouse moves (and published so the sound follows), and one undo step is made at the release.
        int autoTrack{-1};
        int autoLane{-1};
        int autoPoint{-1};
        bool autoChanged{false};
        // Dragging an automation item on a lane's strip (Drag::AutoItem; autoTrack / autoLane / autoBefore / autoWork
        // as above, autoPoint is the item's index): moving it, or changing its length from its right edge.
        bool autoItemResize{false};
        bool autoItemLoop{false};    // Shift was held on the edge: it changes the pattern's length, not the item's
        bool autoItemCopy{false};    // Ctrl was held: the item being dragged is a new linked copy
        double autoItemGrab{0.0};    // how far into the item (in beats) the mouse took it
        // A point drag that edits an item's pattern (not the lane's own points): the pattern, where its beat 0 is on
        // the timeline and how long it is. 0 = the lane's own points.
        std::uint32_t autoPattern{0};
        double autoShift{0.0};
        double autoPatLen{0.0};
        bool autoTension{false};   // the drag bends the segment that starts at autoPoint (instead of moving the point)
        bool autoMoved{false};     // the mouse has left its press spot (a click without a move changes nothing)
        // The value of the point being dragged, as the knob shows it ("-6.0 dB", "30% L"), drawn beside the mouse.
        bool autoReadShown{false};
        char autoReadText[40]{};
        float autoReadX{0.0f};
        float autoReadY{0.0f};
        float autoPressX{0.0f};
        float autoPressY{0.0f};
        std::vector<AutomationLane> autoBefore;
        std::vector<AutomationLane> autoWork;
        // What is being recorded into armed lanes right now (drawn on the lanes); null = nothing. Set once by UiMain.
        const AutomationRecorder* recorder{nullptr};

        // The "+ lane" list: which track it adds a lane to (-1 = closed), where it hangs from, the first row showing
        // and the row under the mouse.
        int autoPickTrack{-1};
        float autoPickX{0.0f};
        float autoPickY{0.0f};
        int autoPickScroll{0};
        std::string autoPickFilter;   // what is typed in the list's search row (UiMain edits it; words, case ignored)
        int autoPickHot{-1};
        // The point under the mouse (for the highlight); -1 = none.
        int autoSelTrack{-1};      // the automation lane that shows its points: the one last clicked (-1: none)
        int autoSelLane{-1};
        int autoHoverTrack{-1};
        int autoHoverLane{-1};
        int autoHoverPoint{-1};
        int autoHoverHandle{-1};
        int autoHoverItem{-1};     // the item whose pattern the hovered point / handle belongs to (-1: the lane's own)   // the segment whose bend handle is under the mouse

        // Selected clip (-1 = none). The index is into the track's clip list.
        int selTrack{-1};
        int selClip{-1};

        // Clip under the mouse (for showing the fade handles).
        int hoverTrack{-1};
        int hoverClip{-1};

        // True while a clip's edge is being dragged, or the mouse is over one: UiMain then shows
        // the left-right resize cursor.
        bool trimCursor{false};
        bool zoomSliderDrag{false};   // the zoom slider handle is being dragged

        // Title-row toolbar. snapIndex: 0 = off, 1 = bar, 2 = 1/4, 3 = 1/8, 4 = 1/16 (see snapStepBeats).
        int snapIndex{4};
        // Audio recording. The header's red dot asks (UiMain arms the track, one at a time, and says why when it cannot).
        int armRequest{-1};
        // The audio takes being recorded (one per armed audio track), each drawn on its track as a clip that grows
        // (UiMain fills these while recording).
        struct RecTake {
            int track{-1};
            double startBeat{0.0};
            double peakBeats{0.0};         // how many beats one value of peaks covers
            std::vector<float> peaks;      // 0..1, one value per RecordSession::kPeakFrames frames
            std::size_t peakSkip{0};       // values at the start of peaks that were heard before the song started (count-in)
        };
        std::vector<RecTake> recTakes;
        // The MIDI takes being recorded (one per armed MIDI track): a red clip that grows with the playhead, with the
        // notes so far (start beats relative to startBeat; durationBeats < 0 = the key is still held).
        struct MidiRecTake {
            int track{-1};
            double startBeat{0.0};
            std::vector<MidiNote> notes;
        };
        std::vector<MidiRecTake> midiRecTakes;
        bool autoRecord{false};    // the AUTO button (in the transport bar): knobs without a lane are recorded into new lanes (not saved)
        bool follow{false};        // scroll along with the playhead while playing
        bool snapOpen{false};      // the SNAP list under its button is showing
        int snapHot{-1};           // the row of that list under the mouse
        bool followPaused{false};  // the user scrolled sideways while playing: leave the view alone until the next play
        bool wasPlaying{false};

        // Loop region, in beats (the transport gets it in frames every frame). hasLoop: a region
        // exists; loopOn: the playhead wraps at its end. Not saved with the project yet, no undo.
        bool hasLoop{false};
        bool loopOn{false};
        double loopStartBeat{0.0};
        double loopEndBeat{0.0};

        // Selected time range (made by dragging in the ruler or on empty lane space). "Add loop"
        // turns it into the loop region.
        bool hasSel{false};
        double selStartBeat{0.0};
        double selEndBeat{0.0};
        // While a region is being dragged out: where it started (snapped), where the mouse went
        // down (pixels), whether it moved far enough to count as a drag, and whether it began in
        // the ruler (a plain click there moves the playhead).
        double regionAnchor{0.0};
        float regionPressX{0.0f};
        bool regionMoved{false};
        bool regionFromRuler{false};
        bool loopEdgeCursor{false};   // the mouse is over a loop edge in the ruler (left-right cursor)

        // Set by a right-click on the ruler or on empty lane space ("open the region menu here").
        // UiMain reads it and sets it back to false.
        bool menuRegion{false};

        void addLoopFromSelection() noexcept {
            if (!hasSel) return;
            loopStartBeat = selStartBeat;
            loopEndBeat = selEndBeat;
            hasLoop = true;
            loopOn = true;
            hasSel = false;
        }

        // A file is being dragged over an audio lane (set by UiMain each frame): the lane and the
        // beat where it would land. dropTrack < 0: nothing to show.
        int dropTrack{-1};
        double dropBeat{0.0};

        // While a clip is dragged: the track's list before the drag (for undo), where inside
        // the clip the mouse grabbed it (in frames), and whether anything moved yet.
        std::vector<AudioClip> dragBefore;
        double grabFrames{0.0};
        int dragSrcTrack{-1};     // where the dragged clip started
        int dragSrcClip{-1};
        int dragCurTrack{-1};     // the track it is over now (differs from dragSrcTrack when moved across)
        std::vector<std::vector<AudioClip>> dragLists;   // every track's list at the start of a move
        std::vector<std::vector<MidiClipInstance>> midiLists;   // the same for MIDI tracks (a MIDI clip move)
        bool dragChanged{false};

        // Set by a double-click on a MIDI clip ("open this clip in the piano roll"). UiMain reads it
        // and sets it back to -1.
        int openRollTrack{-1};
        int openRollClip{-1};

        // Set when "Make Unique" moved a clip to a new pattern, so the piano roll can follow it.
        // UiMain reads it and sets madeUniqueTrack back to -1.
        int madeUniqueTrack{-1};
        int madeUniqueClip{-1};
        std::uint32_t madeUniqueFrom{0};
        std::uint32_t madeUniqueTo{0};

        // Set by a click on the "- Track" button. UiMain reads it and sets it back to false.
        bool removeRequest{false};

        // Set by a right-click on a track name ("open the track menu here"). UiMain reads it and
        // sets menuTrack back to -1. The click also selects that track.
        int menuTrack{-1};
        float menuX{0.0f};
        float menuY{0.0f};

        // Ctrl+Z / Ctrl+Shift+Z pressed. UiMain runs the undo / redo after update() and clears these.
        bool undoRequested{false};
        bool redoRequested{false};

        // Renaming a track in place. renameRequest is set by a double-click on a track name (UiMain
        // starts the edit and sets it back to -1). renameTrack is the track being edited (-1 = none);
        // the text and cursor (a byte offset) are what the box shows. renameCommit is set when the
        // mouse clicks away from the box.
        int renameRequest{-1};
        int renameTrack{-1};
        std::string renameText;
        std::size_t renameCursor{0};
        std::size_t renameAnchor{0};      // the other end of the selection (== cursor: nothing selected)
        bool renameDragging{false};       // the mouse is dragging out a selection
        bool renameCommit{false};
        bool renameInMixer{false};        // the box is in the mixer strip (menu / double-click there), not the track header
        // Filled in by render() for the mouse: where the box is, where the text starts, and the
        // width of the text before each character boundary (renameStops[k] is a byte offset).
        mutable float renameBoxX{0.0f}, renameBoxY{0.0f}, renameBoxW{0.0f}, renameBoxH{0.0f};
        mutable float renameOriginX{0.0f};
        mutable std::vector<std::size_t> renameStops;
        mutable std::vector<float> renameStopW;

        // Same idea for a MIDI clip being dragged (the track's list before the drag, in beats).
        std::vector<MidiClipInstance> midiBefore;
        double grabBeats{0.0};    // where inside the clip the mouse grabbed it
    };

} // namespace aura::ui
