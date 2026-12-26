#pragma once

// Include all UIs
#include "ui/UiSnapshot.hpp"
#include "ui/TransportIndicator.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/MixerWidget.hpp"
#include "ui/TimelineWidget.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/IconAtlas.hpp"
#include "ui/TimelineState.hpp"
#include "ui/BottomPanel.hpp"
#include "ui/SidePanel.hpp"
#include "ui/BrowserWidget.hpp"
#include "ui/InspectorWidget.hpp"
#include "ui/FxPanelWidget.hpp"
#include "ui/ProjectDialog.hpp"
#include "ui/PianoRollWidget.hpp"
#include "ui/SettingsDropdown.hpp"
#include "ui/PopupMenu.hpp"
#include "ui/Toast.hpp"

#include <cstdint>
#include <span>
#include <vector>

class MidiPattern;
class MidiPatternStore;
struct MidiClipInstance;

namespace aura::ui {

class UiWindow;
class OsWindow;
struct MouseInputState;
struct MixerState;

struct RenderStats {
    std::uint64_t framesRendered{0};
    double lastBpm{120.0};
    double lastSongPosBeats{0.0};
    std::int32_t lastBarNumber{0};
    bool lastPlaying{false};
    std::size_t lastTrackCount{0};
};

class UiRenderer {
public:
    // The UI font, for the OS popup menu (it shares the texture with its own GL context).
    [[nodiscard]] const FontAtlas& font() const noexcept { return fontAtlas_; }
    [[nodiscard]] const IconAtlas& icons() const noexcept { return iconAtlas_; }
    // The piano roll filling an OS window (the empty hint when no clip is open). Call after the main
    // window's frame was swapped; it leaves the main context current.
    void renderRollWindow(OsWindow& win, const UiSnapshot& snapshot, const PianoRollState& roll,
                          const MidiPattern* pattern, const MidiClipInstance* instance) noexcept;
    struct CachedScissorProcs {
        ScissorGuard::GlEnableFn glEnable{nullptr};
        ScissorGuard::GlDisableFn glDisable{nullptr};
        ScissorGuard::GlScissorFn glScissor{nullptr};
        bool attempted{false};

        [[nodiscard]] bool valid() const noexcept {
            return glEnable && glDisable && glScissor;
        }
    };

    UiRenderer() = default;
    ~UiRenderer() noexcept = default;

    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;

    // Renders one frame using the window's active OpenGL context and snapshot data.
    void render(
        const UiWindow& window,
        const UiSnapshot& snapshot,
        bool metronomeEnabled = false,
        const MouseInputState& mouse = {},
        const TimelineState* timeline = nullptr,
        const Mixer* mixer = nullptr,
        const MixerState* mixerState = nullptr,
        const BottomPanelState* panelState = nullptr,
        const PianoRollState* rollState = nullptr,
        const MidiPattern* rollPattern = nullptr,
        const MidiClipInstance* rollInstance = nullptr,
        const SidePanelState* leftPanelState = nullptr,
        const SidePanelState* rightPanelState = nullptr,
        const AppSettings* settings = nullptr,
        bool settingsOpen = false,
        const MidiPatternStore* patterns = nullptr,
        const PopupMenuState* trackMenu = nullptr,
        std::span<const PopupMenuItem> trackMenuItems = {},
        const BrowserState* browser = nullptr,   // the left panel's content (and the file being dragged)
        const ToastState* toasts = nullptr,      // app-wide messages, drawn over everything
        TransportExtras transportExtras = {},    // undo / redo / render button state
        const InspectorState* inspector = nullptr,  // the right panel's content
        const ProjectDialogState* projectDialog = nullptr   // the Save As / Open box
    ) noexcept;

    [[nodiscard]] const RenderStats& stats() const noexcept { return stats_; }

private: // Draw UI
    RenderStats stats_{};
    QuadBatch quadBatch_{};
    CachedScissorProcs scissorProcs_{};

    TransportIndicator transportIndicator_{};
    BrowserWidget browserWidget_{};
    InspectorWidget inspectorWidget_{};
    FxPanelWidget fxPanelWidget_{};
    SidePanel leftPanel_{SidePanel::Side::Left};
    SidePanel rightPanel_{SidePanel::Side::Right};
    TimelineWidget timelineWidget_{};
    MixerWidget mixerWidget_{};
    BottomPanel bottomPanel_{};
    PianoRollWidget pianoRollWidget_{};

    FontAtlas fontAtlas_{};
    FontAtlas smallFontAtlas_{};
    bool fontBakeAttempted_{false};
    IconAtlas iconAtlas_{};
    bool iconBakeAttempted_{false};
    std::vector<GlyphQuadPx> glyphScratch_{};
};

} // namespace aura::ui
