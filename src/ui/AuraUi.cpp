// The AURA layout.
//
//   +--------------------------------------------+
//   | drawTopBar     (play, time, master meter)  |
//   +----------+---------------------------------+
//   | track    | drawTimeline (ruler + clips)    |
//   | names    |                                 |
//   +----------+----------------------+----------+
//   | drawMixer (one strip per track) |  MASTER  |
//   +---------------------------------+----------+
//
// Positions are in pixels. x goes right, y goes DOWN.
#include "ui/AuraUi.hpp"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace aura::ui {
namespace {

// ---- Sizes: change these to adjust the layout ----
constexpr float PAD          = 6.0f;    // space between panels
constexpr float TOP_BAR_H    = 48.0f;
constexpr float TRACK_HEAD_W = 156.0f;  // track names column
constexpr float TITLE_H      = 22.0f;
constexpr float RULER_H      = 24.0f;
constexpr float LANE_H       = 54.0f;   // height of one track
constexpr float BEAT_PX      = 20.0f;   // width of one beat (zoom)
constexpr int   BEATS        = 128;     // length of the timeline
constexpr float STRIP_W      = 104.0f;  // one mixer channel
constexpr float MASTER_W     = 96.0f;

// ---- Colours (red, green, blue, opacity) ----
const ImU32 INK   = IM_COL32(40, 40, 40, 255);
const ImU32 SOFT  = IM_COL32(150, 150, 148, 255);
const ImU32 GRID  = IM_COL32(205, 205, 202, 255);
const ImU32 PAPER = IM_COL32(248, 248, 246, 255);
const ImU32 SHADE = IM_COL32(120, 120, 118, 255);
const ImU32 LOUD  = IM_COL32(190, 60, 50, 255);

// ---- Small drawing helpers ----

// Move a point right by x and down by y.
ImVec2 add(ImVec2 p, float x, float y) { return ImVec2(p.x + x, p.y + y); }

// A rectangle with an outline. a = top left, b = bottom right.
void box(ImVec2 a, ImVec2 b, ImU32 fill = PAPER) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(a, b, fill, 3.0f);
    draw->AddRect(a, b, INK, 3.0f);
}

void textCentered(ImVec2 a, ImVec2 b, const char* text) {
    const ImVec2 size = ImGui::CalcTextSize(text);
    const ImVec2 at(std::floor((a.x + b.x - size.x) / 2), std::floor((a.y + b.y - size.y) / 2));
    ImGui::GetWindowDrawList()->AddText(at, INK, text);
}

// An invisible clickable area. We draw on top of it ourselves.
bool clickArea(const char* id, ImVec2 pos, ImVec2 size) {
    ImGui::SetCursorScreenPos(pos);
    return ImGui::InvisibleButton(id, size);
}

// A button that looks pressed when `on` is true. Returns true when clicked.
bool button(const char* id, const char* label, ImVec2 pos, ImVec2 size, bool on) {
    const bool clicked = clickArea(id, pos, size);
    box(pos, add(pos, size.x, size.y), on ? GRID : PAPER);
    textCentered(pos, add(pos, size.x, size.y), label);
    return clicked;
}

// Level bar. level goes from 0 (silent) to 1 (full).
void meter(ImVec2 a, ImVec2 b, float level, bool vertical) {
    level = std::clamp(level, 0.0f, 1.0f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImU32 colour = level > 0.9f ? LOUD : SHADE;
    draw->AddRectFilled(a, b, PAPER);
    if (vertical) {
        draw->AddRectFilled(ImVec2(a.x, b.y - (b.y - a.y) * level), b, colour);
    } else {
        draw->AddRectFilled(a, ImVec2(a.x + (b.x - a.x) * level, b.y), colour);
    }
    draw->AddRect(a, b, INK);
}

// Slider from 0 to 1. Returns true while the user is changing it.
bool slider(const char* id, ImVec2 pos, ImVec2 size, float& value, bool vertical) {
    clickArea(id, pos, size);
    const bool active = ImGui::IsItemActive();
    if (active) {
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        value = vertical ? 1.0f - (mouse.y - pos.y) / size.y
                         : (mouse.x - pos.x) / size.x;
        value = std::clamp(value, 0.0f, 1.0f);
    }

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float shown = std::clamp(value, 0.0f, 1.0f);
    if (vertical) {
        const float x = pos.x + size.x / 2;
        const float y = pos.y + (1.0f - shown) * size.y;
        draw->AddRect(ImVec2(x - 2, pos.y), ImVec2(x + 2, pos.y + size.y), INK);
        box(ImVec2(x - 8, y - 9), ImVec2(x + 8, y + 9));
        draw->AddLine(ImVec2(x - 6, y), ImVec2(x + 6, y), INK, 2.0f);
    } else {
        const float x = pos.x + shown * size.x;
        box(pos, add(pos, size.x, size.y));
        draw->AddRectFilled(add(pos, 1, 1), ImVec2(x, pos.y + size.y - 1), GRID);
        draw->AddLine(ImVec2(x, pos.y), ImVec2(x, pos.y + size.y), INK, 2.0f);
    }
    return active;
}

// ---- Top bar ----
void drawTopBar(AudioEngine& engine, Transport& transport, ImVec2 pos, float width) {
    box(pos, add(pos, width, TOP_BAR_H));
    ImDrawList* draw = ImGui::GetWindowDrawList();
    float x = pos.x + 10;
    const float y = pos.y + 9;
    const ImVec2 square(30, 30);

    if (button("play", "", ImVec2(x, y), square, transport.isPlaying())) transport.play();
    draw->AddTriangleFilled(ImVec2(x + 10, y + 8), ImVec2(x + 10, y + 22), ImVec2(x + 22, y + 15), INK);
    x += 36;

    if (button("pause", "", ImVec2(x, y), square, transport.state() == TransportState::Paused)) {
        transport.pause();
    }
    draw->AddRectFilled(ImVec2(x + 9, y + 8), ImVec2(x + 13, y + 22), INK);
    draw->AddRectFilled(ImVec2(x + 17, y + 8), ImVec2(x + 21, y + 22), INK);
    x += 36;

    if (button("stop", "", ImVec2(x, y), square, false)) transport.stop();
    draw->AddRectFilled(ImVec2(x + 9, y + 9), ImVec2(x + 21, y + 21), INK);
    x += 44;

    // Time as minutes:seconds.hundredths
    char text[32];
    const double seconds = transport.positionSeconds(engine.sampleRate());
    std::snprintf(text, sizeof text, "%02d:%05.2f", static_cast<int>(seconds) / 60, std::fmod(seconds, 60.0));
    box(ImVec2(x, y), ImVec2(x + 80, y + 30));
    textCentered(ImVec2(x, y), ImVec2(x + 80, y + 30), text);
    x += 88;

    // Tempo: drag left/right to change
    float bpm = static_cast<float>(transport.bpm());
    ImGui::SetCursorScreenPos(ImVec2(x, y + 4));
    ImGui::SetNextItemWidth(96);
    if (ImGui::DragFloat("##bpm", &bpm, 0.5f, 20.0f, 300.0f, "%.2f BPM", ImGuiSliderFlags_AlwaysClamp)) {
        transport.setBpm(bpm);
    }
    x += 104;

    // Bar and beat
    const MusicalPosition where =
        transport.positionAtFrames(transport.positionFrames(), engine.sampleRate());
    std::snprintf(text, sizeof text, "BAR %zu  BEAT %d", where.bar, static_cast<int>(where.beatInBar));
    box(ImVec2(x, y), ImVec2(x + 112, y + 30));
    textCentered(ImVec2(x, y), ImVec2(x + 112, y + 30), text);
    x += 122;

    // Master meter, on the right. Hidden if there is no room.
    const UiSnapshot levels = engine.buildUiSnapshot();
    const float right = pos.x + width - 10;
    const float left = std::max(x, right - 170);
    if (right - left > 30) {
        meter(ImVec2(left, y + 4), ImVec2(right, y + 13), levels.masterPeakLeft, false);
        meter(ImVec2(left, y + 17), ImVec2(right, y + 26), levels.masterPeakRight, false);
    }
}

// ---- Timeline ----

// Draws the sound wave inside a clip.
void drawWaveform(const AudioClip& clip, ImVec2 a, ImVec2 b, double framesPerPixel) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float middle = (a.y + b.y) / 2;
    const float half = (b.y - a.y) / 2 - 4;

    // Only draw the part that is on screen
    const float from = std::max(a.x + 2, draw->GetClipRectMin().x);
    const float to = std::min(b.x - 2, draw->GetClipRectMax().x);

    for (float x = from; x < to; x += 2) {
        const std::size_t first =
            clip.sourceOffsetFrame + static_cast<std::size_t>((x - a.x) * framesPerPixel);
        const std::size_t last = first + static_cast<std::size_t>(2 * framesPerPixel);

        float peak = 0.0f;   // loudest sample under this pixel (checks every 32nd)
        for (std::size_t frame = first; frame < last; frame += 32) {
            peak = std::max(peak, std::fabs(clip.data->sampleAt(frame, 0)));
        }
        const float h = std::min(peak, 1.0f) * half + 0.5f;
        draw->AddLine(ImVec2(x, middle - h), ImVec2(x, middle + h), SHADE);
    }
}

void drawTimeline(AudioEngine& engine, Transport& transport, Mixer& mixer, ImVec2 pos, ImVec2 size) {
    ImDrawList* draw = ImGui::GetWindowDrawList();
    box(pos, add(pos, size.x, size.y));
    textCentered(add(pos, TRACK_HEAD_W, 0), add(pos, size.x, TITLE_H), "TIMELINE / ARRANGEMENT VIEW");
    draw->AddLine(add(pos, 0, TITLE_H), add(pos, size.x, TITLE_H), INK);

    const ImVec2 rulerPos = add(pos, TRACK_HEAD_W, TITLE_H);
    const ImVec2 lanesPos = add(rulerPos, 0, RULER_H);
    const ImVec2 lanesSize(size.x - TRACK_HEAD_W - 1, size.y - TITLE_H - RULER_H - 1);

    const double framesPerBeat = transport.samplesPerBeat(engine.sampleRate());
    const double playBeat = static_cast<double>(transport.positionFrames()) / framesPerBeat;
    const int beatsPerBar = std::max(1, static_cast<int>(transport.beatsPerBar()));
    const int tracks = static_cast<int>(mixer.trackCount());

    // 1. The scrolling area with the clips
    float scrollX = 0;
    float scrollY = 0;
    float visibleW = lanesSize.x;
    ImGui::SetCursorScreenPos(lanesPos);
    ImGui::BeginChild("lanes", lanesSize, 0,
        ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_AlwaysVerticalScrollbar);
    {
        ImDrawList* lanes = ImGui::GetWindowDrawList();
        scrollX = ImGui::GetScrollX();
        scrollY = ImGui::GetScrollY();
        visibleW = ImGui::GetWindowWidth() - ImGui::GetStyle().ScrollbarSize;

        const ImVec2 origin = ImGui::GetCursorScreenPos();   // moves when you scroll
        const float totalW = BEATS * BEAT_PX;
        const float totalH = tracks * LANE_H;

        for (int beat = 0; beat <= BEATS; beat++) {          // grid
            const float x = origin.x + beat * BEAT_PX;
            lanes->AddLine(ImVec2(x, origin.y), ImVec2(x, origin.y + totalH),
                           beat % beatsPerBar == 0 ? SOFT : GRID);
        }

        for (int i = 0; i < tracks; i++) {
            const float top = origin.y + i * LANE_H;
            lanes->AddLine(ImVec2(origin.x, top + LANE_H), ImVec2(origin.x + totalW, top + LANE_H), SOFT);

            for (const AudioClip& clip : mixer.trackAt(i).track->clips()) {
                // Turn the clip's position (in audio frames) into pixels
                const float x1 = origin.x + static_cast<float>(clip.timelineStartFrame / framesPerBeat) * BEAT_PX;
                const float x2 = origin.x + static_cast<float>(clip.timelineEndFrame() / framesPerBeat) * BEAT_PX;
                box(ImVec2(x1, top + 4), ImVec2(x2, top + LANE_H - 4));
                drawWaveform(clip, ImVec2(x1, top + 4), ImVec2(x2, top + LANE_H - 4),
                             framesPerBeat / BEAT_PX);
            }
        }

        const float playX = origin.x + static_cast<float>(playBeat) * BEAT_PX;
        lanes->AddLine(ImVec2(playX, origin.y), ImVec2(playX, origin.y + totalH), INK, 1.5f);

        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(totalW, totalH));   // tells ImGui how far you can scroll
    }
    ImGui::EndChild();

    // 2. The ruler: click or drag to jump
    clickArea("ruler", rulerPos, ImVec2(std::max(visibleW, 1.0f), RULER_H));
    if (ImGui::IsItemActive()) {
        const float beat = (ImGui::GetIO().MousePos.x - rulerPos.x + scrollX) / BEAT_PX;
        transport.seek(transport.beatsToFrames(std::max(beat, 0.0f), engine.sampleRate()));
    }
    draw->PushClipRect(rulerPos, add(rulerPos, visibleW, RULER_H), true);
    for (int beat = 0; beat < BEATS; beat += beatsPerBar) {
        const float x = rulerPos.x + beat * BEAT_PX - scrollX;
        char number[16];
        std::snprintf(number, sizeof number, "%d", beat / beatsPerBar + 1);
        draw->AddLine(ImVec2(x, rulerPos.y + 4), ImVec2(x, rulerPos.y + RULER_H), INK);
        draw->AddText(ImVec2(x + 5, rulerPos.y + 5), INK, number);
    }
    const float markX = rulerPos.x + static_cast<float>(playBeat) * BEAT_PX - scrollX;
    draw->AddTriangleFilled(ImVec2(markX - 6, rulerPos.y + 12), ImVec2(markX + 6, rulerPos.y + 12),
                            ImVec2(markX, rulerPos.y + RULER_H), INK);
    draw->PopClipRect();
    draw->AddLine(add(pos, 0, TITLE_H + RULER_H), add(pos, size.x, TITLE_H + RULER_H), INK);

    // 3. Track names on the left, following the vertical scroll
    const ImVec2 headPos = add(pos, 0, TITLE_H + RULER_H);
    ImGui::SetCursorScreenPos(headPos);
    ImGui::BeginChild("heads", ImVec2(TRACK_HEAD_W, lanesSize.y), 0,
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    for (int i = 0; i < tracks; i++) {
        const ImVec2 row = add(headPos, 0, i * LANE_H - scrollY);
        ImGui::GetWindowDrawList()->AddText(add(row, 10, 18), INK, mixer.trackAt(i).track->name().c_str());
        ImGui::GetWindowDrawList()->AddLine(add(row, 0, LANE_H), add(row, TRACK_HEAD_W, LANE_H), SOFT);
    }
    ImGui::EndChild();
    draw->AddLine(add(pos, TRACK_HEAD_W, 0), add(pos, TRACK_HEAD_W, size.y), INK);
}

// ---- Mixer ----

// The parts every strip has: title, two meters, one fader.
bool drawStripBasics(ImVec2 pos, float width, float height, const char* title,
                     float left, float right, float& volume) {
    textCentered(pos, add(pos, width, 20), title);
    ImGui::GetWindowDrawList()->AddLine(add(pos, 0, 20), add(pos, width, 20), INK);

    const float top = pos.y + 28;
    const float bottom = pos.y + height - 10;
    meter(ImVec2(pos.x + 8, top), ImVec2(pos.x + 17, bottom), left, true);
    meter(ImVec2(pos.x + 21, top), ImVec2(pos.x + 30, bottom), right, true);
    return slider("fader", ImVec2(pos.x + width - 36, top + 6), ImVec2(24, bottom - top - 12), volume, true);
}

void drawTrackStrip(MixerTrack& track, ImVec2 pos, float height) {
    float volume = track.getGain();
    if (drawStripBasics(pos, STRIP_W, height, track.track->name().c_str(),
                        track.peakLeft(), track.peakRight(), volume)) {
        track.setGain(volume);
    }

    // Pan knob: drag up/down, double click to centre
    const ImVec2 centre(pos.x + 50, pos.y + 42);
    float pan = track.getPan();
    clickArea("pan", add(centre, -13, -13), ImVec2(26, 26));
    if (ImGui::IsItemActive()) track.setPan(pan - ImGui::GetIO().MouseDelta.y * 0.01f);
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) track.setPan(0.0f);
    pan = track.getPan();
    ImGui::GetWindowDrawList()->AddCircle(centre, 13, INK, 24, 1.5f);
    ImGui::GetWindowDrawList()->AddLine(
        centre, add(centre, std::sin(pan * 2.4f) * 12, -std::cos(pan * 2.4f) * 12), INK, 2.0f);

    const float bottom = pos.y + height - 10;
    if (button("m", "M", ImVec2(pos.x + 41, bottom - 40), ImVec2(18, 18), track.isMuted())) {
        track.setMute(!track.isMuted());
    }
    if (button("s", "S", ImVec2(pos.x + 41, bottom - 19), ImVec2(18, 18), track.isSolo())) {
        track.setSolo(!track.isSolo());
    }
}

void drawMixer(AudioEngine& engine, Mixer& mixer, ImVec2 pos, ImVec2 size) {
    const float tracksW = size.x - MASTER_W - PAD;
    const int tracks = static_cast<int>(mixer.trackCount());

    box(pos, add(pos, tracksW, size.y));
    ImGui::SetCursorScreenPos(pos);
    ImGui::BeginChild("strips", ImVec2(tracksW, size.y), 0,
        ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const bool needsScrollbar = tracks * STRIP_W > tracksW;
        const float height = size.y - (needsScrollbar ? ImGui::GetStyle().ScrollbarSize : 0.0f);

        for (int i = 0; i < tracks; i++) {
            ImGui::PushID(i);   // so each strip's buttons are separate
            drawTrackStrip(mixer.trackAt(i), add(origin, i * STRIP_W, 0), height);
            ImGui::GetWindowDrawList()->AddLine(
                add(origin, (i + 1) * STRIP_W, 0), add(origin, (i + 1) * STRIP_W, height), INK);
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(tracks * STRIP_W, 1));
    }
    ImGui::EndChild();

    // Master strip
    const ImVec2 master = add(pos, tracksW + PAD, 0);
    box(master, add(master, MASTER_W, size.y));
    const UiSnapshot levels = engine.buildUiSnapshot();
    float volume = engine.masterGain();
    ImGui::PushID("master");
    if (drawStripBasics(master, MASTER_W, size.y, "MASTER",
                        levels.masterPeakLeft, levels.masterPeakRight, volume)) {
        engine.setMasterGain(volume);
    }
    ImGui::PopID();
}

} // namespace

void setupStyle() {
    ImGui::StyleColorsLight();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = ImVec2(0, 0);
    style.WindowBorderSize = 0;
    style.FrameBorderSize = 1;
    style.FrameRounding = 3;
    style.FramePadding = ImVec2(6, 4);
    style.ScrollbarSize = 13;
}

void drawAura(AudioEngine& engine, Transport& transport, Mixer& mixer, float dt) {
    // Space bar: play / pause
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
        if (transport.isPlaying()) transport.pause();
        else transport.play();
    }

    // Let the track meters fall back down
    for (std::size_t i = 0; i < mixer.trackCount(); i++) {
        mixer.trackAt(i).meter.decay(std::pow(0.02f, dt));
    }

    // One ImGui window that fills the whole program window
    const ImGuiViewport* view = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(view->WorkPos);
    ImGui::SetNextWindowSize(view->WorkSize);
    ImGui::Begin("AURA", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground);

    // Split the height: top bar, timeline, mixer
    const ImVec2 start = add(view->WorkPos, PAD, PAD);
    const float width = view->WorkSize.x - PAD * 2;
    const float rest = view->WorkSize.y - TOP_BAR_H - PAD * 4;
    const float mixerH = std::clamp(rest * 0.34f, 130.0f, 220.0f);
    const float timelineH = rest - mixerH;

    drawTopBar(engine, transport, start, width);
    drawTimeline(engine, transport, mixer, add(start, 0, TOP_BAR_H + PAD), ImVec2(width, timelineH));
    drawMixer(engine, mixer, add(start, 0, TOP_BAR_H + PAD + timelineH + PAD), ImVec2(width, mixerH));

    ImGui::End();
}

} // namespace aura::ui
