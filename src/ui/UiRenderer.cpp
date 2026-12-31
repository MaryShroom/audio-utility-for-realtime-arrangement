#include "ui/UiRenderer.hpp"
#include "ui/OsWindow.hpp"
#include "ui/UiWindow.hpp"
#include "ui/Layout2D.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/TextDraw.hpp"
#include "ui/AuraTheme.hpp"
#include "MidiClip.hpp"
#include "Mixer.hpp"
#include "MidiTrack.hpp"

#include <SDL2/SDL_opengl.h>
#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>

namespace aura::ui {

namespace {

float sanitizePeak(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.5f);
}

float clamp01(float v) noexcept {
    if (!std::isfinite(v) || v <= 0.0f) return 0.0f;
    return std::min(v, 1.0f);
}

void drawBoxPx(
    QuadBatch& batch,
    RectPx r,
    int vw,
    int vh,
    ColorRgb fill = theme::kPaper,
    ColorRgb border = theme::kInk
) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    addRectPx(batch, r, vw, vh, fill.r, fill.g, fill.b);
    emitRectOutlinePx(batch, r, vw, vh, 1.0f, border.r, border.g, border.b);
}

void drawCenteredTextInBox(
    QuadBatch& batch,
    const FontAtlas& font,
    const char* text,
    RectPx box,
    int vw,
    int vh,
    ColorRgb color,
    std::vector<GlyphQuadPx>& scratch
) noexcept {
    if (box.w <= 0.0f || box.h <= 0.0f || !text || text[0] == '\0') return;
    const float textW = font.measureTextWidth(text);
    const float lineH = font.ascent() - font.descent();
    const float x = std::floor(box.x + (box.w - textW) * 0.5f);
    const float top = std::floor(box.y + (box.h - lineH) * 0.5f);
    emitTextPx(
        batch,
        font,
        text,
        x,
        top + font.ascent(),
        vw,
        vh,
        color.r,
        color.g,
        color.b,
        scratch,
        &box
    );
}

void drawHorizontalMeter(
    QuadBatch& batch,
    RectPx r,
    float level,
    int vw,
    int vh
) noexcept {
    if (r.w <= 0.0f || r.h <= 0.0f) return;
    const float clamped = clamp01(level);
    const ColorRgb fillCol = clamped > 0.9f ? theme::kLoud : theme::kShade;
    addRectPx(batch, r, vw, vh, theme::kPaper.r, theme::kPaper.g, theme::kPaper.b);
    if (clamped > 0.0f) {
        addRectPx(
            batch,
            RectPx{r.x, r.y, r.w * clamped, r.h},
            vw,
            vh,
            fillCol.r,
            fillCol.g,
            fillCol.b
        );
    }
    emitRectOutlinePx(batch, r, vw, vh, 1.0f, theme::kInk.r, theme::kInk.g, theme::kInk.b);
}

template <typename FnPtr>
bool loadGlFunc(FnPtr& outFn, const char* name) noexcept {
    void* ptr = SDL_GL_GetProcAddress(name);
    if (!ptr) return false;
    outFn = reinterpret_cast<FnPtr>(ptr);
    return true;
}

bool ensureScissorProcs(UiRenderer::CachedScissorProcs& procs) noexcept {
    if (!procs.attempted) {
        procs.attempted = true;
        bool ok = true;
        ok = ok && loadGlFunc(procs.glEnable, "glEnable");
        ok = ok && loadGlFunc(procs.glDisable, "glDisable");
        ok = ok && loadGlFunc(procs.glScissor, "glScissor");
        if (!ok || !procs.valid()) {
            procs.glEnable = nullptr;
            procs.glDisable = nullptr;
            procs.glScissor = nullptr;
        }
    }
    return procs.valid();
}

void formatTime(char* out, std::size_t n, double seconds) noexcept {
    const long long cs = static_cast<long long>(std::floor(std::max(0.0, seconds) * 100.0 + 1e-6));
    std::snprintf(out, n, "%02lld:%02lld.%02lld", cs / 6000, (cs / 100) % 60, cs % 100);
}

void formatBarBeat(char* out, std::size_t n, int bar, double beatInBarQuarters, int denom) noexcept {
    const double unit = 4.0 / std::max(1, denom);                           // one beat, in quarter notes
    const double beatPos = std::max(0.0, beatInBarQuarters - 1.0) / unit;   // 0-based, in beat units
    const int beat = static_cast<int>(beatPos);
    const int ticks = std::min(999, static_cast<int>((beatPos - beat) * 1000.0 + 1e-6));
    std::snprintf(out, n, "%03d:%02d.%03d", std::max(1, bar), beat + 1, ticks);
}

} // namespace

void UiRenderer::renderRollWindow(OsWindow& win, const UiSnapshot& snapshot, const PianoRollState& roll,
                                  const MidiPattern* pattern, const MidiClipInstance* instance) noexcept {
    if (!win.isOpen()) return;
    const bool hasScissor = ensureScissorProcs(scissorProcs_);   // the same function pointers in every context
    const auto enableFn = hasScissor ? scissorProcs_.glEnable : nullptr;
    const auto disableFn = hasScissor ? scissorProcs_.glDisable : nullptr;
    const auto scissorFn = hasScissor ? scissorProcs_.glScissor : nullptr;

    win.beginFrame(theme::kPaper);
    const int w = win.drawableWidth();
    const int h = win.drawableHeight();
    // The SNAP strip on top, the notes under it: the same split as the floating roll panel.
    const RectPx whole = BottomPanel::osWindowInnerRect(w, h);
    const RectPx bounds = BottomPanel::contentRect(whole);
    win.batch().begin();
    // The pin sits at the right end of the strip (not on native Wayland: SDL cannot do it there).
    const bool pin = OsWindow::alwaysOnTopWorks();
    bottomPanel_.renderSnapStrip(win.batch(), roll, smallFontAtlas_, win.glyphScratch(),
                                 BottomPanel::floatingStripRect(whole), w, h, enableFn, disableFn, scissorFn,
                                 pin ? BottomPanel::osPinReserved() : 0.0f);
    if (pin) BottomPanel::renderOsPin(win.batch(), iconAtlas_, BottomPanel::floatingStripRect(whole), win.alwaysOnTop(), w, h);
    if (pattern == nullptr || instance == nullptr) {
        pianoRollWidget_.renderEmpty(win.batch(), fontAtlas_, win.glyphScratch(), bounds, w, h,
                                     enableFn, disableFn, scissorFn);
    } else {
        const double playheadBeats = snapshot.songPosBeats - instance->startBeat + instance->offsetBeats;
        pianoRollWidget_.render(win.batch(), roll, *pattern, playheadBeats,
                                instance->offsetBeats, instance->offsetBeats + instance->lengthBeats,
                                snapshot.beatsPerBar, fontAtlas_, win.glyphScratch(), bounds, w, h,
                                enableFn, disableFn, scissorFn);
    }
    win.batch().flush();
    win.endFrame();
}

void UiRenderer::render(
    const UiWindow& window,
    const UiSnapshot& snapshot,
    bool metronomeEnabled,
    const MouseInputState& mouse,
    const TimelineState* timeline,
    const Mixer* mixer,
    const MixerState* mixerState,
    const BottomPanelState* panelState,
    const PianoRollState* rollState,
    const MidiPattern* rollPattern,
    const MidiClipInstance* rollInstance,
    const SidePanelState* leftPanelState,
    const SidePanelState* rightPanelState,
    const AppSettings* settings,
    bool settingsOpen,
    const MidiPatternStore* patterns,
    const PopupMenuState* trackMenu,
    std::span<const PopupMenuItem> trackMenuItems,
    const BrowserState* browser,
    const ToastState* toasts,
    TransportExtras transportExtras,
    const InspectorState* inspector,
    const ProjectDialogState* projectDialog
) noexcept {
    if (!window.isValid()) return;

    const bool effectiveSettingsOpen = settingsOpen && (settings != nullptr);

    const int w = std::max(1, window.drawableWidth());
    const int h = std::max(1, window.drawableHeight());

    // Match UiMain.cpp's light warm-gray canvas background.
    glClearColor(theme::kClear.r, theme::kClear.g, theme::kClear.b, 1.0f);

    glViewport(0, 0, w, h);
    glClear(GL_COLOR_BUFFER_BIT);

    const float preferredPanelH = (panelState != nullptr) ? panelState->customHeightPx : 0.0f;
    const bool panelCollapsed = (panelState != nullptr) ? panelState->collapsed : false;
    const float preferredLeftW = (leftPanelState != nullptr) ? leftPanelState->customWidthPx : 0.0f;
    const bool leftCollapsed = (leftPanelState != nullptr) ? leftPanelState->collapsed : false;
    const float preferredRightW = (rightPanelState != nullptr) ? rightPanelState->customWidthPx : 0.0f;
    const bool rightCollapsed = (rightPanelState != nullptr) ? rightPanelState->collapsed : false;
    const MainLayout layout = computeMainLayout(
        w,
        h,
        /*allowMixer=*/!(panelState != nullptr && panelState->allFloating()),   // with every tab floating the bottom panel is gone
        preferredPanelH,
        panelCollapsed,
        /*allowSidePanels=*/true,
        preferredLeftW,
        leftCollapsed,
        preferredRightW,
        rightCollapsed,
        leftPanelState != nullptr && leftPanelState->floating,
        rightPanelState != nullptr && rightPanelState->floating
    );

    if (!fontBakeAttempted_) {
        fontBakeAttempted_ = true;
        const char* candidates[] = {
            "assets/fonts/Inter-Regular.ttf",
            "assets/fonts/DejaVuSans.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/TTF/DejaVuSans.ttf"
        };
        for (const char* path : candidates) {
            if (fontAtlas_.bakeFromFile(path, 14.0f, 512, 512)) {
                smallFontAtlas_.bakeFromFile(path, 10.0f, 512, 512);
                break;
            }
        }
    }

    if (!iconBakeAttempted_) {
        iconBakeAttempted_ = true;
        iconAtlas_.build(16);
    }

    // Top bar: TransportIndicator draws play/pause/stop/metronome slots & icons; we layer
    // AuraUi's time, BPM, bar/beat boxes, and right-aligned master meters.
    quadBatch_.begin();
    const TransportButtonRects buttons =
        TransportIndicator::computeButtonRects(layout.transport, w, h);
    transportIndicator_.render(
        quadBatch_, snapshot, metronomeEnabled, layout.transport, w, h, mouse,
        PanelVisibility{!layout.leftCollapsed, !layout.collapsed, !layout.rightCollapsed},
        effectiveSettingsOpen, transportExtras);

    emitRectOutlinePx(
        quadBatch_,
        layout.transport,
        w,
        h,
        1.0f,
        theme::kInk.r,
        theme::kInk.g,
        theme::kInk.b
    );

    const float rowY = layout.transport.y + 9.0f;
    constexpr float kSlotH = 30.0f;
    if (buttons.record.w > 0.0f) {
        iconAtlas_.drawInSlot(quadBatch_, IconId::Record, buttons.record, w, h, theme::kLoud);
    }
    if (transportExtras.pianoKeys && buttons.pianoKeys.w > 0.0f) {
        drawCenteredTextInBox(quadBatch_, fontAtlas_, transportExtras.pianoLabel, buttons.pianoKeys, w, h,
                              theme::kPaper, glyphScratch_);
    }
    const float buttonsEndX = (buttons.pianoKeys.w > 0.0f)
                            ? (buttons.pianoKeys.x + buttons.pianoKeys.w)
                            : (buttons.metronome.w > 0.0f)
                            ? (buttons.metronome.x + buttons.metronome.w)
                            : (buttons.autoRec.w > 0.0f)
                            ? (buttons.autoRec.x + buttons.autoRec.w)
                            : (buttons.stop.w > 0.0f
                            ? (buttons.stop.x + buttons.stop.w)
                            : (layout.transport.x + 10.0f + 36.0f + 36.0f + 32.0f));
    float x = buttonsEndX + 12.0f;

    const double sr = snapshot.sampleRate > 0 ? static_cast<double>(snapshot.sampleRate) : 48000.0;
    const double bpm = std::max(20.0, snapshot.bpm);

    // Time
    char timeBuf[32]{};
    formatTime(timeBuf, sizeof(timeBuf), snapshot.positionSeconds);
    const RectPx timeBox{x, rowY, 80.0f, kSlotH};
    drawBoxPx(quadBatch_, timeBox, w, h);
    drawCenteredTextInBox(quadBatch_, fontAtlas_, timeBuf, timeBox, w, h, theme::kInk, glyphScratch_);
    x += 88.0f;

    // BPM
    char bpmBuf[32]{};
    std::snprintf(bpmBuf, sizeof(bpmBuf), "%.2f BPM", bpm);
    const RectPx bpmBox{x, rowY, 96.0f, kSlotH};
    drawBoxPx(quadBatch_, bpmBox, w, h);
    drawCenteredTextInBox(quadBatch_, fontAtlas_, bpmBuf, bpmBox, w, h, theme::kInk, glyphScratch_);
    x += 104.0f;

    // Bar:Beat.Ticks
    char posBuf[48]{};
    formatBarBeat(posBuf, sizeof(posBuf), snapshot.barNumber, snapshot.beatInBar, snapshot.timeSigDenom);
    const RectPx posBox{x, rowY, 112.0f, kSlotH};
    drawBoxPx(quadBatch_, posBox, w, h);
    drawCenteredTextInBox(quadBatch_, fontAtlas_, posBuf, posBox, w, h, theme::kInk, glyphScratch_);
    x += 122.0f;

    // The Render... button's label (the button itself is drawn above): a percentage while it runs.
    if (buttons.render.w > 0.0f) {
        const bool rendering = transportExtras.renderProgress >= 0.0f;
        char renderBuf[16]{};
        if (rendering) {
            std::snprintf(renderBuf, sizeof(renderBuf), "%d%%",
                          static_cast<int>(std::clamp(transportExtras.renderProgress, 0.0f, 1.0f) * 100.0f));
        } else {
            std::snprintf(renderBuf, sizeof(renderBuf), "Render...");
        }
        drawCenteredTextInBox(quadBatch_, fontAtlas_, renderBuf, buttons.render, w, h,
                              rendering ? theme::kPaper : theme::kInk, glyphScratch_);
    }

    // Meters stop short of the buttons left of the settings button (undo, redo, render, theme).
    const float right = (buttons.undo.w > 0.0f)
                      ? (buttons.undo.x - 8.0f)
                      : (buttons.theme.w > 0.0f)
                      ? (buttons.theme.x - 8.0f)
                      : (buttons.settings.w > 0.0f)
                      ? (buttons.settings.x - 8.0f)
                      : (layout.transport.x + layout.transport.w - 10.0f);
    const float left = std::max(x, right - 170.0f);
    if (right - left > 16.0f) {   // still fits, if short, at 640 px wide
        drawHorizontalMeter(
            quadBatch_,
            RectPx{left, rowY + 4.0f, right - left, 9.0f},
            snapshot.masterPeakLeft,
            w,
            h
        );
        drawHorizontalMeter(
            quadBatch_,
            RectPx{left, rowY + 17.0f, right - left, 9.0f},
            snapshot.masterPeakRight,
            w,
            h
        );
    }

    quadBatch_.flush();

    const bool hasScissor = ensureScissorProcs(scissorProcs_);
    const auto enableFn = hasScissor ? scissorProcs_.glEnable : nullptr;
    const auto disableFn = hasScissor ? scissorProcs_.glDisable : nullptr;
    const auto scissorFn = hasScissor ? scissorProcs_.glScissor : nullptr;

    // Timeline workspace
    static const TimelineState kIdleTimeline{};
    timelineWidget_.render(
        quadBatch_,
        snapshot,
        timeline != nullptr ? *timeline : kIdleTimeline,
        mixer,
        patterns,
        fontAtlas_,
        smallFontAtlas_,
        iconAtlas_,
        glyphScratch_,
        layout.timeline,
        w,
        h,
        enableFn,
        disableFn,
        scissorFn
    );

    // "+ Track" sits in the strip under the track names.
    static const PopupMenuState kClosedMenu{};
    const PopupMenuState& trackMenuState = (trackMenu != nullptr) ? *trackMenu : kClosedMenu;
    const RectPx trackButton = TimelineWidget::addButtonRect(layout.timeline);
    if (trackButton.w > 0.0f) {
        quadBatch_.begin();
        PopupMenu::renderButton(quadBatch_, trackMenuState, mouse, smallFontAtlas_, glyphScratch_,
                                "+ Track", trackButton, w, h);
        // "- Track": for the selected track, so it is grey while none is selected.
        const RectPx removeButton = TimelineWidget::removeButtonRect(layout.timeline);
        const bool canRemove = timeline != nullptr && mixer != nullptr && timeline->selTrack >= 0 &&
            static_cast<std::size_t>(timeline->selTrack) < mixer->trackCount() &&
            !mixer->trackAt(static_cast<std::size_t>(timeline->selTrack)).isRemoved();
        PopupMenu::renderButton(quadBatch_, kClosedMenu, mouse, smallFontAtlas_, glyphScratch_,
                                "- Track", removeButton, w, h, canRemove);
        quadBatch_.flush();
    }

    static const SidePanelState kDefaultSidePanel{};
    // Draw what the layout actually shows: a panel can be folded by lack of space even when
    // the user has not collapsed it, and its chevron must match.
    SidePanelState leftState = (leftPanelState != nullptr) ? *leftPanelState : kDefaultSidePanel;
    SidePanelState rightState = (rightPanelState != nullptr) ? *rightPanelState : kDefaultSidePanel;
    leftState.collapsed = layout.leftCollapsed;
    rightState.collapsed = layout.rightCollapsed;

    if (layout.leftPanelVisible) {
        leftPanel_.render(
            quadBatch_, leftState, "BROWSER", fontAtlas_, iconAtlas_, glyphScratch_,
            layout.leftPanel, w, h, enableFn, disableFn, scissorFn);
        if (browser != nullptr && !leftState.collapsed) {
            browserWidget_.render(
                quadBatch_, *browser, smallFontAtlas_, iconAtlas_, glyphScratch_,
                SidePanel::contentRect(layout.leftPanel, false), w, h, enableFn, disableFn, scissorFn);
        }
    }

    if (layout.rightPanelVisible) {
        rightPanel_.render(
            quadBatch_, rightState, "INSPECTOR", fontAtlas_, iconAtlas_, glyphScratch_,
            layout.rightPanel, w, h, enableFn, disableFn, scissorFn);
        if (inspector != nullptr && !rightState.collapsed) {
            inspectorWidget_.render(
                quadBatch_, *inspector, smallFontAtlas_, glyphScratch_,
                SidePanel::contentRect(layout.rightPanel, false), w, h, enableFn, disableFn, scissorFn);
        }
    }

    auto drawSideGrip = [&](RectPx hr, bool resizing) noexcept {
        if (hr.w <= 0.0f || hr.h <= 0.0f) return;
        const bool activeHandle = resizing || pointInRect(hr, mouse.x, mouse.y);
        const float gripH = activeHandle ? 64.0f : 36.0f;
        const ColorRgb gripCol = activeHandle ? theme::kInk : theme::kSoft;

        quadBatch_.begin();
        addRectPx(
            quadBatch_,
            RectPx{
                std::floor(hr.x + (hr.w - 2.0f) * 0.5f) + 1.0f,
                std::floor(hr.y + (hr.h - gripH) * 0.5f),
                2.0f,
                gripH
            },
            w, h, gripCol.r, gripCol.g, gripCol.b
        );
        quadBatch_.flush();
    };

    drawSideGrip(layout.leftResizeHandle, leftState.resizing);
    drawSideGrip(layout.rightResizeHandle, rightState.resizing);

    if (layout.resizeHandle.w > 0.0f && layout.resizeHandle.h > 0.0f) {
        const bool isResizing = (panelState != nullptr) && panelState->resizing;
        const bool isHovered = pointInRect(layout.resizeHandle, mouse.x, mouse.y);
        const bool activeHandle = isResizing || isHovered;
        const RectPx& hr = layout.resizeHandle;
        const float gripW = activeHandle ? 64.0f : 36.0f;
        const ColorRgb gripCol = activeHandle ? theme::kInk : theme::kSoft;

        quadBatch_.begin();
        addRectPx(
            quadBatch_,
            RectPx{std::floor(hr.x + (hr.w - gripW) * 0.5f),
                std::floor(hr.y + (hr.h - 2.0f) * 0.5f) + 1.0f, gripW, 2.0f},
                w, h, gripCol.r, gripCol.g, gripCol.b);
        quadBatch_.flush();
    }

    // What a bottom panel tab shows: the mixer or the piano roll, in `content`.
    static const PianoRollState kDefaultRoll{};
    const PianoRollState& roll = (rollState != nullptr) ? *rollState : kDefaultRoll;
    auto drawTabBody = [&](BottomPanelState::Tab tab, RectPx content) noexcept {
        if (content.w <= 0.0f || content.h <= 0.0f) return;
        if (tab == BottomPanelState::Tab::Fx) {
            if (inspector != nullptr) {
                fxPanelWidget_.render(
                    quadBatch_, *inspector, smallFontAtlas_, glyphScratch_, content, w, h, enableFn, disableFn, scissorFn);
            }
        } else if (tab == BottomPanelState::Tab::PianoRoll && (rollPattern == nullptr || rollInstance == nullptr)) {
            pianoRollWidget_.renderEmpty(
                quadBatch_, fontAtlas_, glyphScratch_, content, w, h, enableFn, disableFn, scissorFn);
        } else if (tab == BottomPanelState::Tab::PianoRoll) {
            const double playheadBeats =
            snapshot.songPosBeats - rollInstance->startBeat + rollInstance->offsetBeats;
            pianoRollWidget_.render(
                quadBatch_, roll, *rollPattern, playheadBeats,
                rollInstance->offsetBeats, rollInstance->offsetBeats + rollInstance->lengthBeats,
                snapshot.beatsPerBar,
                fontAtlas_, glyphScratch_, content, w, h, enableFn, disableFn, scissorFn);
        } else {
            const float mixerScrollPx = (mixerState != nullptr) ? mixerState->scrollPx : 0.0f;
            MixerRenameView renameView;
            if (timeline != nullptr && timeline->renameInMixer && timeline->renameTrack >= 0) {
                renameView = MixerRenameView{timeline->renameTrack, &timeline->renameText,
                                             timeline->renameCursor, timeline->renameAnchor};
            }
            mixerWidget_.render(
                quadBatch_, snapshot, fontAtlas_, glyphScratch_, content, w, h,
                enableFn, disableFn, scissorFn, mixerScrollPx,
                mixerState != nullptr && mixerState->drag == MixerState::Drag::HorizontalScrollbar,
                &renameView);
        }
    };

    // The docked bottom panel: the strip with the tabs that are docked, then the showing tab.
    auto drawDockedPanel = [&](RectPx rect, bool shownCollapsed) noexcept {
        static const BottomPanelState kDefaultPanel{};
        BottomPanelState panel = (panelState != nullptr) ? *panelState : kDefaultPanel;
        panel.collapsed = shownCollapsed;   // what is shown, not only what the user asked for
        const RectPx content = BottomPanel::contentRect(rect, panel.collapsed);

        bottomPanel_.renderTabBar(
            quadBatch_, panel, roll, smallFontAtlas_, iconAtlas_, glyphScratch_, rect, w, h,
            enableFn, disableFn, scissorFn);

        if (!panel.collapsed) drawTabBody(panel.tab, content);
    };

    // Docked bottom panel first: every floating panel is drawn over it.
    if (!(panelState != nullptr && panelState->allFloating()) && layout.mixerVisible) {
        drawDockedPanel(layout.mixer, layout.collapsed);
    }

    // Floating side panels, then the floating bottom panel on top of them.
    auto drawFloatingSide = [&](const SidePanelState* st, SidePanel::Side side, const SidePanel& panelObj,
                                const char* title, bool withBrowser, bool withInspector = false) noexcept {
        if (st == nullptr || !st->floating) return;
        const RectPx frame = SidePanel::floatingRect(*st, side, w, h);
        panelObj.renderFloating(
            quadBatch_, *st, title, smallFontAtlas_, iconAtlas_, glyphScratch_, frame, w, h,
            enableFn, disableFn, scissorFn);
        if (withBrowser && browser != nullptr) {
            browserWidget_.render(
                quadBatch_, *browser, smallFontAtlas_, iconAtlas_, glyphScratch_,
                SidePanel::floatingBodyRect(frame), w, h, enableFn, disableFn, scissorFn);
        }
        if (withInspector && inspector != nullptr) {
            inspectorWidget_.render(
                quadBatch_, *inspector, smallFontAtlas_, glyphScratch_,
                SidePanel::floatingBodyRect(frame), w, h, enableFn, disableFn, scissorFn);
        }
        panelObj.renderFloating(   // the border last, so nothing drawn in the body can cover it
            quadBatch_, *st, title, smallFontAtlas_, iconAtlas_, glyphScratch_, frame, w, h,
            enableFn, disableFn, scissorFn, /*borderOnly=*/true);
    };
    drawFloatingSide(leftPanelState, SidePanel::Side::Left, leftPanel_, "BROWSER", true);
    drawFloatingSide(rightPanelState, SidePanel::Side::Right, rightPanel_, "INSPECTOR", false, true);

    // Floating bottom panel tabs: the one clicked last is in front.
    if (panelState != nullptr && panelState->anyFloating()) {
        const BottomPanelState::Tab order[2] = {panelState->backTab(), panelState->floatTop};
        for (const BottomPanelState::Tab tab : order) {
            if (!panelState->isFloatingInApp(tab)) continue;
            const RectPx frame = BottomPanel::floatingRect(*panelState, tab, w, h);
            bottomPanel_.renderFloatingFrame(
                quadBatch_, *panelState, tab, roll, smallFontAtlas_, iconAtlas_, glyphScratch_, frame, w, h,
                enableFn, disableFn, scissorFn);
            drawTabBody(tab, BottomPanel::floatingBodyRect(BottomPanel::floatingInnerRect(frame), tab));
            bottomPanel_.renderFloatingFrame(   // the border last: the body would cover it
                quadBatch_, *panelState, tab, roll, smallFontAtlas_, iconAtlas_, glyphScratch_, frame, w, h,
                enableFn, disableFn, scissorFn, /*borderOnly=*/true);
        }
    }

    // Settings dropdown goes last so it covers everything under it.
    if (effectiveSettingsOpen) {
        quadBatch_.begin();
        SettingsDropdown::render(quadBatch_, *settings, mouse, fontAtlas_, smallFontAtlas_,
                                 glyphScratch_, buttons.settings, w, h);
        quadBatch_.flush();
    }

    if (trackMenuState.open && PopupMenu::anchorFor(trackMenuState, trackButton).w > 0.0f) {
        quadBatch_.begin();
        PopupMenu::render(quadBatch_, trackMenuState, mouse, fontAtlas_, glyphScratch_, trackButton,
                          trackMenuItems, w, h);
        quadBatch_.flush();
    }

    // The file being dragged out of the browser follows the mouse, over everything else.
    if (browser != nullptr && browser->dragging) {
        browserWidget_.renderDragGhost(
            quadBatch_, *browser, smallFontAtlas_, glyphScratch_, mouse.x, mouse.y, w, h,
            enableFn, disableFn, scissorFn);
    }

    // The Save As / Open box: over the program, under the messages.
    if (projectDialog != nullptr && projectDialog->mode != ProjectDialogState::Mode::None) {
        quadBatch_.begin();
        ProjectDialog::render(quadBatch_, *projectDialog, fontAtlas_, glyphScratch_, w, h);
        quadBatch_.flush();
    }

    // App-wide messages: over everything, even a dragged file.
    if (toasts != nullptr && !toasts->items.empty()) {
        quadBatch_.begin();
        ToastWidget::render(quadBatch_, *toasts, fontAtlas_, glyphScratch_, w, h);
        quadBatch_.flush();
    }

    // Track visible track/meter bounds from snapshot without allocating.
    const std::size_t count = std::min(snapshot.trackCount, kMaxSnapshotTracks);
    float maxPeak = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        const float l = sanitizePeak(snapshot.tracks[i].peakLeft);
        const float r = sanitizePeak(snapshot.tracks[i].peakRight);
        maxPeak = std::max(maxPeak, std::max(l, r));
    }

    ++stats_.framesRendered;
    stats_.lastBpm = snapshot.bpm;
    stats_.lastSongPosBeats = snapshot.songPosBeats;
    stats_.lastBarNumber = snapshot.barNumber;
    stats_.lastPlaying = snapshot.playing;
    stats_.lastTrackCount = count;
    (void)maxPeak;
    (void)sr;
}

} // namespace aura::ui
