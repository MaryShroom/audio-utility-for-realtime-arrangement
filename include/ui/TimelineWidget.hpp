#pragma once

#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/TimelineState.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>
#include <string>
#include <string_view>

class Mixer;
class MidiPatternStore;
class Transport;
class UndoStack;

namespace aura::ui {

class QuadBatch;

class TimelineWidget {
public:
    // Sizes in pixels. Same numbers as AuraUi.
    static constexpr float kTitleH = 22.0f;
    static constexpr float kMarkerH = 14.0f;     // strip above the ruler for markers / flags (placeholder)
    static constexpr float kRulerH = 24.0f;
    static constexpr float kLoopH = 12.0f;       // strip below the ruler for the loop band
    static constexpr float kLanesTop = kTitleH + kMarkerH + kRulerH + kLoopH;   // where the lanes start
    static constexpr float kLaneH = 54.0f;       // height of one track
    static constexpr float kCollapsedH = 26.0f;  // height of a collapsed track: name and fold arrow only
    static constexpr float kBusRowH = 26.0f;     // height of a return bus's row at the bottom (name and "A" button only)
    static constexpr float kAutoRowH = 64.0f;    // height of one automation lane under a track
    static constexpr float kAutoAddH = 22.0f;    // the "+ lane" row at the bottom of an open track's lanes
    static constexpr float kMinLaneH = 50.0f;    // a lane dragged smaller than this stops (the header's buttons need the room)
    static constexpr float kMaxLaneH = 300.0f;
    static constexpr float kLaneGrabPx = 3.0f;   // grab zone each side of a lane's bottom edge, in the names column
    static constexpr float kHeadW = 156.0f;      // width of the track names column
    static constexpr float kBeatPx = 20.0f;      // width of one beat at the default zoom
    static constexpr float kMinBeatPx = 4.0f;    // zoomed all the way out
    static constexpr float kMaxBeatPx = 160.0f;  // zoomed all the way in
    static constexpr float kZoomStep = 1.25f;    // one key press
    static constexpr int   kBeats = 128;           // length of the timeline
    static constexpr float kButtonGap = 4.0f;    // between "+ Track" and "- Track"
    static constexpr float kScrollbarSize = 13.0f;
    static constexpr float kMinPaneFrac = 0.1f;   // the splitter keeps 10% for each pane
    static constexpr float kPaneGap = 4.0f;      // between the track pane and the bus pane under it
    static constexpr float kWheelStepX = 60.0f;
    static constexpr float kWheelStepY = 54.0f;

    // Where the "+ Track" button goes: the empty cell left of the ruler, above the first track name.
    // Always there (empty only if the timeline is too small to hold it).
    [[nodiscard]] static RectPx addButtonRect(RectPx bounds) noexcept;

    // "- Track", next to "+ Track" (right half of the same cell). Empty when the cell is empty.
    // A click sets TimelineState::removeRequest; UiMain removes the selected track (asking first when it has clips).
    [[nodiscard]] static RectPx removeButtonRect(RectPx bounds) noexcept;

    // The zoom slider: the empty cell above "+ Track", left of the title. Empty if the timeline is too small.
    [[nodiscard]] static RectPx zoomSliderRect(RectPx bounds) noexcept;
    static constexpr float kSliderHandleW = 8.0f;

    // What is under a point, for dropping a file from the browser: the lane and the beat there
    // (not snapped). `valid` is false outside the lanes or below the last track.
    struct DropTarget {
        bool valid{false};
        bool midi{false};
        std::size_t track{0};
        double beat{0.0};
    };
    [[nodiscard]] static DropTarget dropTargetAt(const TimelineState& state, RectPx bounds, std::size_t trackCount,
                                                 const Mixer* mixer, float x, float y) noexcept;

    // The toolbar in the title row, right of the zoom slider: the SNAP dropdown, FOLLOW, LOOP, the zoom readout.
    // A group that does not fit the width is left out (its rects are empty), right to left.
    static constexpr int kSnapChoices = 5;
    struct TitleBar {
        RectPx snapLabel{};
        RectPx snapButton{};              // shows the current snap; a click opens the list
        RectPx snapList[kSnapChoices]{};  // the list's rows, under the button
        RectPx follow{};
        RectPx loop{};
        RectPx readout{};
    };
    [[nodiscard]] static TitleBar titleBar(RectPx bounds) noexcept;
    [[nodiscard]] static const char* snapName(int index) noexcept;
    // Grid step in beats for a snap choice; 0 = snapping off.
    [[nodiscard]] static double snapStepBeats(int index, double beatsPerBar) noexcept;

    // The strip under the track names (beside the horizontal scrollbar). Empty if there is none.
    [[nodiscard]] static RectPx cornerRect(RectPx bounds, std::size_t trackCount,
                                           float beatPx = kBeatPx) noexcept;

    // Mouse input: ruler scrubbing, scrollbars, mouse wheel. Call once per frame before render().
    static void update(
        TimelineState& state,
        const MouseInputState& mouse,
        float dtSec,
        RectPx bounds,
        Transport& transport,
        unsigned int sampleRate,
        std::size_t trackCount,
        Mixer* mixer,
        UndoStack* undo,
        MidiPatternStore* patterns = nullptr   // for duplicating / making MIDI clips unique
    ) noexcept;

    void render(
        QuadBatch& batch,
        const UiSnapshot& snapshot,
        const TimelineState& state,
        const Mixer* mixer,
        const MidiPatternStore* patterns,
        const FontAtlas& font,
        const FontAtlas& smallFont,
        const IconAtlas& icons,
        std::vector<GlyphQuadPx>& glyphScratch,
        RectPx bounds,
        int viewportW,
        int viewportH,
        ScissorGuard::GlEnableFn glEnableFn,
        ScissorGuard::GlDisableFn glDisableFn,
        ScissorGuard::GlScissorFn glScissorFn
    ) const noexcept;
};

} // namespace aura::ui
