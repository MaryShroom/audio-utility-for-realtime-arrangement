#include "ui/InspectorWidget.hpp"
#include "SynthSettings.hpp"

#include "ui/FxPanelWidget.hpp"
#include "ui/PaintKit.hpp"
#include "ui/TextEdit.hpp"
#include "ui/SmoothScroll.hpp"
#include "ui/TrackColours.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace aura::ui {

using namespace paintkit;

namespace {

bool visible(RectPx body) noexcept {
    return body.w >= InspectorWidget::kMinBodyW && body.h > 60.0f;
}

// Is `needle` somewhere in `hay`, ignoring upper / lower case? (No allocation: modeOf is noexcept.)
bool containsNoCase(const std::string& hay, const std::string& needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    for (std::size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        std::size_t k = 0;
        while (k < needle.size() &&
               std::tolower(static_cast<unsigned char>(hay[i + k])) == std::tolower(static_cast<unsigned char>(needle[k]))) ++k;
        if (k == needle.size()) return true;
    }
    return false;
}

} // namespace

InspectorWidget::Mode InspectorWidget::modeOf(const InspectorState& s) noexcept {
    Mode m;
    m.hasTrack = s.view.hasTrack;
    m.midi = s.view.hasTrack && s.view.midi;
    m.hasClip = s.view.hasTrack && s.view.hasClip;
    m.audioClip = m.hasClip && !s.view.clipMidi;
    m.sendSlots = std::clamp(s.view.sendSlots, 1, static_cast<int>(kSends));
    m.addSendOk = s.view.sendSlots < static_cast<int>(kSends);
    m.addBusOk = s.view.buses < kBuses;
    m.tab = std::clamp(s.tab, 0, static_cast<int>(kSectionCount) - 1);
    m.fxAvailable = s.view.fxAvailable;
    m.fxAddOk = s.view.fxCount < static_cast<int>(InspectorView::kFxSlots);
    m.fxPicking = s.fxPicking && s.view.fxAvailable;
    if (m.fxPicking && s.view.fxPlugins != nullptr) {
        const std::string& filter = s.editField == InspectorState::Filter ? s.editText : s.fxFilter;
        for (std::size_t i = 0; i < s.view.fxPlugins->size(); ++i) {
            if (!containsNoCase((*s.view.fxPlugins)[i], filter)) continue;
            if (m.pickCount < kMaxPick) m.pickIdx[static_cast<std::size_t>(m.pickCount++)] = static_cast<int>(i);
            ++m.pickTotal;
        }
    }
    for (std::size_t i = 0; i < InspectorView::kFxSlots; ++i) {
        m.fxParams[i] = !s.view.fx[i].used ? -1 : s.view.fxBottomShown ? 0 : std::clamp(s.view.fx[i].paramCount, 0, 4);
        m.fxGui[i] = s.view.fx[i].used && s.view.fx[i].hasGui;
        m.fxSc[i] = s.view.fx[i].used && s.view.fx[i].hasSidechain;
        for (std::size_t j = 0; j < InspectorView::kFxSlots && s.view.fx[i].used; ++j) {
            if (j < i && s.view.fx[j].used) m.fxUp[i] = true;
            if (j > i && s.view.fx[j].used) m.fxDown[i] = true;
        }
    }
    return m;
}

InspectorWidget::Geo InspectorWidget::geo(RectPx body, const Mode& m, float scrollY) noexcept {
    Geo g;
    const float x = body.x + kPad;
    const float w = std::max(0.0f, body.w - 2.0f * kPad);
    const float boxX = x + kLabelW;
    const float boxW = std::max(0.0f, w - kLabelW);
    // The tab row stays put; everything under it scrolls.
    const float tabW = body.w / static_cast<float>(kSectionCount);
    for (std::size_t i = 0; i < kSectionCount; ++i) {
        const float x0 = std::floor(body.x + tabW * static_cast<float>(i));
        const float x1 = std::floor(body.x + tabW * static_cast<float>(i + 1));
        g.tab[i] = RectPx{x0, body.y, x1 - x0, kTabH};
    }
    float y = body.y + kTabH + kPad - scrollY;

    if (m.tab == SecTrack) {
        if (m.hasTrack) {
            g.name = RectPx{boxX, y, boxW, kBoxH};
            y += kBoxH + 6.0f;
            const float sw = std::min(kSwatch, boxW / static_cast<float>(g.swatch.size()));
            for (std::size_t i = 0; i < g.swatch.size(); ++i) {
                g.swatch[i] = RectPx{boxX + static_cast<float>(i) * sw, y, sw - 1.0f, kSwatch};
            }
            y += kSwatch + 8.0f;
            g.type = RectPx{x, y, w, 16.0f};
            y += 16.0f + 6.0f;
            g.vol = RectPx{boxX, y, boxW, kBoxH};
            y += kBoxH + 6.0f;
            g.pan = RectPx{boxX, y, boxW, kBoxH};
            y += kBoxH + 8.0f;
            g.mute = RectPx{boxX, y, 30.0f, kBtnH};
            g.solo = RectPx{boxX + 36.0f, y, 30.0f, kBtnH};
            y += kBtnH;
            {   // where a take comes from
                y += 14.0f;
                g.inputTitle = RectPx{x, y, w, 16.0f};
                y += 16.0f + 4.0f;
                if (m.midi) {
                    g.midiSource = RectPx{x, y, w, kBtnH};
                    y += kBtnH + 4.0f;
                    const float stepW = std::min(24.0f, w * 0.2f);
                    g.chDown = RectPx{x, y, stepW, kBtnH};
                    g.chValue = RectPx{x + stepW + 2.0f, y, std::max(0.0f, w - 2.0f * stepW - 4.0f), kBtnH};
                    g.chUp = RectPx{x + w - stepW, y, stepW, kBtnH};
                    y += kBtnH;
                } else {
                    const float gap = 3.0f;
                    const float bw = std::max(0.0f, (w - gap * 2.0f) / 3.0f);
                    for (std::size_t i = 0; i < 3; ++i) {
                        g.audioIn[i] = RectPx{x + static_cast<float>(i) * (bw + gap), y, bw, kBtnH};
                    }
                    y += kBtnH + 4.0f;
                    g.audioDevice = RectPx{x, y, w, kBtnH};
                    y += kBtnH + 4.0f;
                    g.monitor = RectPx{x, y, w, kBtnH};
                    y += kBtnH + 4.0f;
                    const float stepW = std::min(24.0f, w * 0.2f);
                    g.offDown = RectPx{x, y, stepW, kBtnH};
                    g.offValue = RectPx{x + stepW + 2.0f, y, std::max(0.0f, w - 2.0f * stepW - 4.0f), kBtnH};
                    g.offUp = RectPx{x + w - stepW, y, stepW, kBtnH};
                    y += kBtnH;
                }
            }
            if (m.midi) {   // the track's own synth: waveform buttons, then attack / decay / sustain / release
                y += 14.0f;
                g.synthTitle = RectPx{x, y, w, 16.0f};
                y += 16.0f + 4.0f;
                const float gap = 3.0f;
                const float bw = std::max(0.0f, (w - gap * 3.0f) / 4.0f);
                for (std::size_t i = 0; i < 4; ++i) {
                    g.synthWave[i] = RectPx{x + static_cast<float>(i) * (bw + gap), y, bw, kBtnH};
                }
                y += kBtnH + 8.0f;
                for (std::size_t i = 0; i < 4; ++i) {
                    g.synthAdsr[i] = RectPx{boxX, y, boxW, kBoxH};
                    y += kBoxH + 6.0f;
                }
                y -= 6.0f;
            }
        } else {
            g.noTrack = RectPx{x, y, w, 16.0f};
            y += 16.0f;
        }
        y += 14.0f;
    }

    if (m.tab == SecSends) {
        if (m.hasTrack) {
            for (int i = 0; i < m.sendSlots; ++i) {
                auto& row = g.send[static_cast<std::size_t>(i)];
                row.on = RectPx{x, y, 26.0f, kBtnH};
                const float preW = 36.0f;
                const float busX = x + 26.0f + 4.0f;
                const float busW = std::max(0.0f, w - 26.0f - 4.0f - preW - 4.0f);
                row.bus = RectPx{busX, y, busW, kBtnH};
                row.pre = RectPx{busX + busW + 4.0f, y, preW, kBtnH};
                y += kBtnH + 4.0f;
                row.level = RectPx{x, y, w, kBoxH};
                y += kBoxH + 8.0f;
            }
            const float half = std::max(0.0f, (w - 4.0f) * 0.5f);
            g.addSend = RectPx{x, y, half, kBtnH};
            g.addBus = RectPx{x + half + 4.0f, y, half, kBtnH};
            y += kBtnH + 6.0f;
        } else {
            g.noSends = RectPx{x, y, w, 16.0f};
            y += 16.0f + 14.0f;
        }
    }

    if (m.tab == SecFx) {
        g.fxTarget = RectPx{x, y, w, kBtnH};
        y += kBtnH + 8.0f;
        if (m.fxAvailable && m.fxPicking) {
            g.pickHint = RectPx{x, y, w, 16.0f};
            y += 20.0f;
            g.pickFilter = RectPx{x, y, w, kBoxH};
            y += kBoxH + 6.0f;
            for (int i = 0; i < m.pickCount; ++i) {
                g.pick[static_cast<std::size_t>(i)] = RectPx{x, y, w, kBtnH};
                y += kBtnH + 3.0f;
            }
            y += 5.0f;
            g.pickCancel = RectPx{x, y, w, kBtnH};
            y += kBtnH;
        } else if (m.fxAvailable) {
            for (std::size_t i = 0; i < InspectorView::kFxSlots; ++i) {
                if (m.fxParams[i] < 0) continue;
                auto& row = g.fx[i];
                row.on = RectPx{x, y, 26.0f, kBtnH};
                row.remove = RectPx{x + w - 22.0f, y, 22.0f, kBtnH};
                row.down = RectPx{row.remove.x - 2.0f - 18.0f, y, 18.0f, kBtnH};
                row.up = RectPx{row.down.x - 2.0f - 18.0f, y, 18.0f, kBtnH};
                row.name = RectPx{x + 26.0f + 6.0f, y, std::max(0.0f, row.up.x - 4.0f - (x + 26.0f + 6.0f)), kBtnH};
                y += kBtnH + 4.0f;
                if (m.fxGui[i]) {
                    row.open = RectPx{x, y, w, kBtnH};
                    y += kBtnH + 4.0f;
                }
                if (m.fxSc[i]) {
                    row.sidechain = RectPx{x, y, w, kBtnH};
                    y += kBtnH + 4.0f;
                }
                for (int p = 0; p < m.fxParams[i]; ++p) {
                    row.param[static_cast<std::size_t>(p)] = RectPx{x, y, w, kBoxH};
                    y += kBoxH + 4.0f;
                }
                y += 8.0f;
            }
            const float half = std::max(0.0f, (w - 4.0f) * 0.5f);
            g.fxAdd[0] = RectPx{x, y, half, kBtnH};
            g.fxAdd[1] = RectPx{x + half + 4.0f, y, half, kBtnH};
            y += kBtnH + 4.0f;
            g.fxAddPlugin = RectPx{x, y, w, kBtnH};
            y += kBtnH;
        } else {
            g.noFx = RectPx{x, y, w, 16.0f};
            y += 16.0f;
        }
    }

    if (m.tab == SecClip) {
        g.clipName = RectPx{x, y, w, 16.0f};
        y += 18.0f;
        if (m.hasClip) {
            g.clipInfo = RectPx{x, y, w, 16.0f};
            y += 22.0f;
            if (m.audioClip) {
                g.clipGain = RectPx{boxX, y, boxW, kBoxH};
                y += kBoxH + 4.0f;
                for (RectPx& f : g.field) {
                    f = RectPx{boxX, y, boxW, kBoxH};
                    y += kBoxH + 4.0f;
                }
                y += 4.0f;
                g.btnA = RectPx{x, y, std::min(w, 90.0f), kBtnH};
            } else {
                const float stepW = 22.0f;   // the [-] and [+] buttons
                g.transDown = RectPx{boxX, y, stepW, kBoxH};
                g.transValue = RectPx{boxX + stepW + 2.0f, y, std::max(0.0f, boxW - 2.0f * stepW - 4.0f), kBoxH};
                g.transUp = RectPx{boxX + boxW - stepW, y, stepW, kBoxH};
                y += kBoxH + 8.0f;
                const float half = std::max(0.0f, (w - 4.0f) * 0.5f);
                g.btnA = RectPx{x, y, half, kBtnH};
                g.btnB = RectPx{x + half + 4.0f, y, half, kBtnH};
            }
            y += kBtnH;
        }
    }
    g.bottom = y + kPad;
    return g;
}

float InspectorWidget::contentHeight(RectPx body, const Mode& m) noexcept {
    return geo(body, m, 0.0f).bottom - body.y;
}

float InspectorWidget::maxScroll(RectPx body, const Mode& m) noexcept {
    return std::max(0.0f, contentHeight(body, m) - body.h);
}

namespace {
constexpr float kGainMinDb = -60.0f;
constexpr float kGainMaxDb = 12.0f;
}

namespace {
constexpr float kSynthMax[3] = {SynthSettings::kMaxAttack, SynthSettings::kMaxDecay, SynthSettings::kMaxRelease};
// index 0 attack, 1 decay, 2 sustain, 3 release -> which of the three log ranges (or -1 for sustain)
int synthRange(int idx) noexcept { return idx == 2 ? -1 : idx == 3 ? 2 : idx; }
}

float InspectorWidget::synthPosToValue(int idx, float pos) noexcept {
    pos = std::clamp(pos, 0.0f, 1.0f);
    const int r = synthRange(std::clamp(idx, 0, 3));
    if (r < 0) return pos;
    const float lo = SynthSettings::kMinSeconds;
    return lo * std::pow(kSynthMax[r] / lo, pos);
}

float InspectorWidget::synthValueToPos(int idx, float value) noexcept {
    const int r = synthRange(std::clamp(idx, 0, 3));
    if (r < 0) return std::clamp(value, 0.0f, 1.0f);
    const float lo = SynthSettings::kMinSeconds;
    if (!(value > lo)) return 0.0f;
    return std::clamp(std::log(value / lo) / std::log(kSynthMax[r] / lo), 0.0f, 1.0f);
}

float InspectorWidget::synthDefault(int idx) noexcept {
    const SynthSettings d;
    return idx == 0 ? d.attack : idx == 1 ? d.decay : idx == 2 ? d.sustain : d.release;
}

std::string InspectorWidget::synthText(int idx, float value) {
    char buf[24];
    if (idx == 2) std::snprintf(buf, sizeof buf, "%d%%", static_cast<int>(std::lround(std::clamp(value, 0.0f, 1.0f) * 100.0f)));
    else if (value < 0.01f) std::snprintf(buf, sizeof buf, "%.1f ms", static_cast<double>(value) * 1000.0);
    else if (value < 1.0f) std::snprintf(buf, sizeof buf, "%d ms", static_cast<int>(std::lround(value * 1000.0f)));
    else std::snprintf(buf, sizeof buf, "%.2f s", static_cast<double>(value));
    return buf;
}

float InspectorWidget::gainToPos(float gain) noexcept {
    if (!(gain > 0.0f)) return 0.0f;
    const float db = std::clamp(20.0f * std::log10(gain), kGainMinDb, kGainMaxDb);
    return (db - kGainMinDb) / (kGainMaxDb - kGainMinDb);
}

float InspectorWidget::posToGain(float pos) noexcept {
    pos = std::clamp(pos, 0.0f, 1.0f);
    if (pos < 0.005f) return 0.0f;   // the very left end: silence
    const float zero = gainToPos(1.0f);
    if (std::abs(pos - zero) < 0.012f) return 1.0f;   // snap to 0 dB
    const float db = kGainMinDb + pos * (kGainMaxDb - kGainMinDb);
    return std::pow(10.0f, db / 20.0f);
}

std::string InspectorWidget::gainText(float gain) {
    if (!(gain > 0.0f)) return "-inf dB";
    const float db = 20.0f * std::log10(gain);
    char buf[24];
    if (std::abs(db) < 0.05f) return "0.0 dB";
    std::snprintf(buf, sizeof buf, "%+.1f dB", db);
    return buf;
}

std::string InspectorWidget::numberText(double seconds) {
    if (!std::isfinite(seconds) || seconds < 0.0) seconds = 0.0;
    char buf[32];
    std::snprintf(buf, sizeof buf, "%.3f", seconds);
    return buf;
}

std::string InspectorWidget::panText(float pan) {
    const int pct = static_cast<int>(std::lround(std::abs(pan) * 100.0f));
    if (pct == 0) return "Pan  C";
    char buf[24];
    std::snprintf(buf, sizeof buf, "Pan  %c%d", pan < 0.0f ? 'L' : 'R', pct);
    return buf;
}

void InspectorWidget::beginEdit(InspectorState& s, int field) noexcept {
    const InspectorView& v = s.view;
    if (field == InspectorState::Filter) {   // the plugin search box: starts empty, no track needed
        s.editText = s.fxFilter;
        s.editField = field;
        s.editAnchor = 0;
        s.editCursor = s.editText.size();
        return;
    }
    if (!v.hasTrack) return;
    if (field == InspectorState::Name) {
        s.editText = v.trackName;
    } else if (field >= InspectorState::Start && field <= InspectorState::FadeOut) {
        if (!v.hasClip || v.clipMidi) return;
        s.editText = numberText(v.seconds[static_cast<std::size_t>(field - 1)]);
    } else if (field == InspectorState::ClipGain) {
        if (!v.hasClip || v.clipMidi) return;
        char buf[24];
        const float db = v.clipGain > 0.0f ? std::clamp(20.0f * std::log10(v.clipGain), kGainMinDb, kGainMaxDb) : kGainMinDb;
        std::snprintf(buf, sizeof buf, "%.1f", db);
        s.editText = buf;
    } else {
        return;
    }
    s.editField = field;
    s.editTrack = v.track;
    s.editClip = v.hasClip ? v.clip : -1;
    s.editAnchor = 0;   // everything selected: typing replaces the old text
    s.editCursor = s.editText.size();
}

void InspectorWidget::update(InspectorState& s, const MouseInputState& mouse, const MouseInputState& rawMouse,
                             float dtSec, RectPx body) noexcept {
    const InspectorView& v = s.view;
    if (!visible(body)) {   // hidden (folded, or too small): let go of anything in progress
        s.editField = InspectorState::None;
        s.drag = 0;
        s.fxDrag = false;
        return;
    }
    const Mode mode = modeOf(s);
    const float most = maxScroll(body, mode);
    const bool overBody = pointInRect(body, mouse.x, mouse.y);
    if (overBody && mouse.wheelY != 0.0f && !mouse.ctrlHeld && s.editField == InspectorState::None && s.drag == 0) {
        s.targetScrollY -= mouse.wheelY * scrollStep(kWheelPx, body.h);
    }
    s.targetScrollY = std::clamp(s.targetScrollY, 0.0f, most);
    glideTo(s.scrollY, s.targetScrollY, dtSec);
    s.scrollY = std::clamp(s.scrollY, 0.0f, most);
    const Geo g = geo(body, mode, s.scrollY);

    // A box being edited owns the keyboard until Enter, Esc or a click elsewhere.
    if (s.editField != InspectorState::None) {
        namespace te = textedit;
        const int f = s.editField;
        const bool isFilter = f == InspectorState::Filter;
        const bool isNumber = f != InspectorState::Name && !isFilter;
        const bool stale = isFilter ? !(s.fxPicking && mode.tab == SecFx)
                         : (!v.hasTrack || v.track != s.editTrack ||
                            (isNumber && (!v.hasClip || v.clipMidi || v.clip != s.editClip)));
        const RectPx box = isFilter ? g.pickFilter : f == InspectorState::ClipGain ? g.clipGain
                         : isNumber ? g.field[static_cast<std::size_t>(f - 1)] : g.name;
        const bool inBox = pointInRect(box, mouse.x, mouse.y);
        if (stale || rawMouse.deselectPressed) {   // Esc, or the selection moved on: cancel
            s.editField = InspectorState::None;
            return;
        }
        if (rawMouse.enterKey || (mouse.leftPressed && !inBox)) {
            if (isFilter) {
                s.fxFilter = s.editText;
            } else if (!isNumber) {
                if (s.editText.find_first_not_of(' ') != std::string::npos && s.editText != v.trackName) {
                    s.renameReady = true;
                    s.renameText = s.editText;
                }
            } else if (f == InspectorState::ClipGain) {
                // dB: "-6", "+3.5", "0 dB". At or below the slider's lowest value = silence.
                char* end = nullptr;
                const double db = std::strtod(s.editText.c_str(), &end);
                if (end != s.editText.c_str() && !std::isnan(db)) {   // "-inf" is fine: silence
                    const float gain = db <= kGainMinDb ? 0.0f
                        : std::pow(10.0f, static_cast<float>(std::min(db, static_cast<double>(kGainMaxDb))) / 20.0f);
                    s.clipGainReady = true;
                    s.newClipGain = gain;
                    if (gain != v.clipGain) {   // one undo step, like the double-click reset
                        s.commitReady = true;
                        s.commitKind = 4;
                        s.commitFrom = v.clipGain;
                        s.commitTo = gain;
                    }
                }
            } else {
                char* end = nullptr;
                const double val = std::strtod(s.editText.c_str(), &end);
                if (end != s.editText.c_str() && std::isfinite(val) && val >= 0.0) {
                    s.fieldReady = true;
                    s.fieldIndex = f;
                    s.fieldSeconds = val;
                }
            }
            s.editField = InspectorState::None;
            if (rawMouse.enterKey) return;
            // (a click elsewhere committed: it still acts below)
        } else {
            std::string& txt = s.editText;
            std::size_t& cur = s.editCursor;
            std::size_t& anc = s.editAnchor;
            cur = std::min(cur, txt.size());
            anc = std::min(anc, txt.size());
            const bool extend = rawMouse.shiftHeld;
            if (rawMouse.selectAllPressed) te::selectAll(txt, cur, anc);
            if (rawMouse.text[0] != '\0') te::insert(txt, cur, anc, rawMouse.text, isNumber ? kMaxNumberBytes : kMaxNameBytes);
            if (rawMouse.backspaceKey) te::backspace(txt, cur, anc);
            if (rawMouse.deleteKey) te::del(txt, cur, anc);
            if (rawMouse.leftKey) te::moveLeft(txt, cur, anc, extend);
            if (rawMouse.rightKey) te::moveRight(txt, cur, anc, extend);
            if (rawMouse.homeKey) te::moveHome(cur, anc, extend);
            if (rawMouse.endKey) te::moveEnd(txt, cur, anc, extend);
            return;
        }
    }

    // A slider being dragged follows the raw mouse, even outside the panel.
    if (s.drag != 0) {
        if (!rawMouse.leftDown || !v.hasTrack || v.track != s.dragTrack) {
            const bool gone = !v.hasTrack || v.track != s.dragTrack;
            const float now = s.drag == 1 ? v.gain : s.drag == 2 ? v.pan
                              : s.drag == 4 ? v.clipGain
                              : s.drag >= 5 ? v.synth[static_cast<std::size_t>(s.drag - 5)]
                              : v.sends[static_cast<std::size_t>(s.dragSend)].level;
            if (!gone && now != s.dragFrom) {   // the finished drag is one undo step
                s.commitReady = true;
                s.commitKind = s.drag;
                s.commitSend = s.dragSend;
                s.commitFrom = s.dragFrom;
                s.commitTo = now;
            }
            s.drag = 0;
            return;
        }
        const RectPx r = s.drag == 1 ? g.vol : s.drag == 2 ? g.pan : s.drag == 4 ? g.clipGain
                       : s.drag >= 5 ? g.synthAdsr[static_cast<std::size_t>(s.drag - 5)]
                       : g.send[static_cast<std::size_t>(s.dragSend)].level;
        const float f = r.w > 0.0f ? std::clamp((rawMouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
        if (s.drag >= 5) {
            s.synthAdsrReady = true;
            s.synthIdx = s.drag - 5;
            s.newSynthValue = synthPosToValue(s.synthIdx, f);
        } else if (s.drag == 4) {
            s.clipGainReady = true;
            s.newClipGain = posToGain(f);
        } else if (s.drag == 3) {
            s.sendLevelReady = true;
            s.sendIdx = s.dragSend;
            s.newSendLevel = f;
        } else if (s.drag == 1) {
            s.gainReady = true;
            s.newGain = f;
        } else {
            float p = f * 2.0f - 1.0f;
            if (std::abs(p) < kPanSnap) p = 0.0f;
            s.panReady = true;
            s.newPan = p;
        }
        return;
    }

    const auto at = [&](RectPx r) { return overBody && r.w > 0.0f && pointInRect(r, mouse.x, mouse.y); };

    if (mouse.leftPressed) {   // a tab: show that section
        for (std::size_t i = 0; i < kSectionCount; ++i) {
            if (!at(g.tab[i])) continue;
            if (s.tab != static_cast<int>(i)) {
                s.tab = static_cast<int>(i);
                s.scrollY = s.targetScrollY = 0.0f;
            }
            return;
        }
    }
    // A slider of the FX tab follows the raw mouse until the button is let go.
    if (s.fxDrag) {
        const auto slot = static_cast<std::size_t>(s.fxDragSlot);
        const auto par = static_cast<std::size_t>(s.fxDragParam);
        const bool gone = slot >= InspectorView::kFxSlots || !v.fx[slot].used || par >= 4 ||
                          static_cast<int>(par) >= v.fx[slot].paramCount;
        if (gone) { s.fxDrag = false; return; }
        if (!rawMouse.leftDown) {
            s.fxDrag = false;
            const float now = v.fx[slot].params[par].value;
            if (now != s.fxDragFrom) {   // the finished drag is one undo step
                s.fxCommitReady = true;
                s.fxSlot = s.fxDragSlot;
                s.fxParam = s.fxDragParam;
                s.fxCommitFrom = s.fxDragFrom;
                s.fxCommitTo = now;
            }
            return;
        }
        const RectPx r = g.fx[slot].param[par];
        s.fxParamReady = true;
        s.fxSlot = s.fxDragSlot;
        s.fxParam = s.fxDragParam;
        s.newFxNorm = r.w > 0.0f ? std::clamp((rawMouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
        return;
    }
    if (mode.tab == SecFx && (mouse.leftPressed || mouse.leftDoubleClicked)) {
        for (std::size_t i = 0; i < InspectorView::kFxSlots; ++i) {
            if (!v.fx[i].used) continue;
            const auto& row = g.fx[i];
            for (int p = 0; p < std::clamp(v.fx[i].paramCount, 0, 4); ++p) {
                const RectPx r = row.param[static_cast<std::size_t>(p)];
                if (!at(r)) continue;
                s.fxSlot = static_cast<int>(i);
                s.fxParam = p;
                if (v.fx[i].params[static_cast<std::size_t>(p)].choice) {
                    if (mouse.leftPressed) s.fxChoiceReady = true;   // (the second click of a double-click steps again)
                } else if (mouse.leftDoubleClicked) {
                    s.fxResetReady = true;
                } else {
                    s.fxDrag = true;
                    s.fxDragSlot = static_cast<int>(i);
                    s.fxDragParam = p;
                    s.fxDragFrom = v.fx[i].params[static_cast<std::size_t>(p)].value;
                    s.fxParamReady = true;
                    s.newFxNorm = r.w > 0.0f ? std::clamp((mouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
                }
                return;
            }
        }
    }
    if (mode.tab == SecFx && mouse.leftPressed) {
        if (at(g.fxTarget)) {   // track -> bus 1 -> bus 2 ... -> track
            s.fxTarget = s.fxTarget + 1 < v.buses ? s.fxTarget + 1 : -1;
            s.fxPicking = false;
            return;
        }
        if (mode.fxPicking) {
            if (at(g.pickFilter)) { beginEdit(s, InspectorState::Filter); return; }
            for (int i = 0; i < mode.pickCount; ++i) {
                if (at(g.pick[static_cast<std::size_t>(i)])) {
                    s.fxPickReady = true;
                    s.fxPickIndex = mode.pickIdx[static_cast<std::size_t>(i)];
                    s.fxPicking = false;
                    return;
                }
            }
            if (at(g.pickCancel)) s.fxPicking = false;
            return;
        }
        if (at(g.fxAddPlugin) && mode.fxAddOk) {   // the search box is ready for typing
            s.fxPicking = true;
            s.fxFilter.clear();
            beginEdit(s, InspectorState::Filter);
            return;
        }
        for (std::size_t i = 0; i < InspectorView::kFxSlots; ++i) {
            if (!v.fx[i].used) continue;
            if (at(g.fx[i].on)) { s.fxBypassReady = true; s.fxSlot = static_cast<int>(i); return; }
            if (at(g.fx[i].remove)) { s.fxRemoveReady = true; s.fxSlot = static_cast<int>(i); return; }
            if (mode.fxUp[i] && at(g.fx[i].up)) { s.fxMoveReady = true; s.fxMoveDir = -1; s.fxSlot = static_cast<int>(i); return; }
            if (mode.fxDown[i] && at(g.fx[i].down)) { s.fxMoveReady = true; s.fxMoveDir = 1; s.fxSlot = static_cast<int>(i); return; }
            if (mode.fxGui[i] && at(g.fx[i].open)) { s.fxOpenReady = true; s.fxSlot = static_cast<int>(i); return; }
            if (mode.fxSc[i] && at(g.fx[i].sidechain)) { s.fxSidechainReady = true; s.fxSlot = static_cast<int>(i); return; }
            if (at(g.fx[i].name)) { s.fxSel = static_cast<int>(i); s.fxSelectReady = true; return; }
        }
        for (int t = 0; t < 2; ++t) {
            if (at(g.fxAdd[static_cast<std::size_t>(t)]) && mode.fxAddOk) {
                s.fxAddReady = true;
                s.fxAddType = t;
                return;
            }
        }
        return;
    }
    if (!v.hasTrack) return;

    // Right-click (or Ctrl+click) on the clip's gain slider: type the value in dB.
    if ((mouse.rightPressed || (mouse.leftPressed && mouse.ctrlHeld)) && at(g.clipGain) && v.hasClip && !v.clipMidi) {
        beginEdit(s, InspectorState::ClipGain);
        return;
    }

    if (mouse.leftDoubleClicked) {
        if (at(g.name)) { beginEdit(s, InspectorState::Name); return; }
        if (at(g.transValue) && v.hasClip && v.clipMidi) {   // transpose back to 0
            if (v.clipTranspose != 0) { s.transposeReady = true; s.transposeReset = true; }
            return;
        }
        if (at(g.clipGain) && v.hasClip && !v.clipMidi) {   // the clip's gain back to 0 dB, one undo step
            s.clipGainReady = true;
            s.newClipGain = 1.0f;
            if (v.clipGain != 1.0f) {
                s.commitReady = true;
                s.commitKind = 4;
                s.commitFrom = v.clipGain;
                s.commitTo = 1.0f;
            }
            return;
        }
        for (std::size_t i = 0; i < kSends; ++i) {
            if (at(g.send[i].level)) {   // a send's level back to 0, one undo step
                s.sendLevelReady = true;
                s.sendIdx = static_cast<int>(i);
                s.newSendLevel = 0.0f;
                if (v.sends[i].level != 0.0f) {
                    s.commitReady = true;
                    s.commitKind = 3;
                    s.commitSend = static_cast<int>(i);
                    s.commitFrom = v.sends[i].level;
                    s.commitTo = 0.0f;
                }
                return;
            }
        }
        for (int i = 0; i < 4; ++i) {   // a synth envelope slider back to its default, one undo step
            if (!at(g.synthAdsr[static_cast<std::size_t>(i)])) continue;
            const float from = v.synth[static_cast<std::size_t>(i)];
            const float to = synthDefault(i);
            s.synthAdsrReady = true;
            s.synthIdx = i;
            s.newSynthValue = to;
            if (from != to) {
                s.commitReady = true;
                s.commitKind = 5 + i;
                s.commitFrom = from;
                s.commitTo = to;
            }
            return;
        }
        if (at(g.vol) || at(g.pan)) {   // back to full volume / centre, one undo step
            const bool isVol = at(g.vol);
            const float from = isVol ? v.gain : v.pan;
            const float to = isVol ? 1.0f : 0.0f;
            (isVol ? s.gainReady : s.panReady) = true;
            (isVol ? s.newGain : s.newPan) = to;
            if (from != to) {
                s.commitReady = true;
                s.commitKind = isVol ? 1 : 2;
                s.commitFrom = from;
                s.commitTo = to;
            }
            return;
        }
    }
    if (!mouse.leftPressed) return;

    for (std::size_t i = 0; i < g.swatch.size(); ++i) {
        if (at(g.swatch[i])) {
            if (v.colour != static_cast<std::uint8_t>(i)) {
                s.colourReady = true;
                s.newColour = static_cast<std::uint8_t>(i);
            }
            return;
        }
    }
    if (at(g.vol) || at(g.pan)) {
        s.drag = at(g.vol) ? 1 : 2;
        s.dragTrack = v.track;
        s.dragFrom = s.drag == 1 ? v.gain : v.pan;
        const RectPx r = s.drag == 1 ? g.vol : g.pan;
        const float f = r.w > 0.0f ? std::clamp((mouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
        if (s.drag == 1) {
            s.gainReady = true;
            s.newGain = f;
        } else {
            float p = f * 2.0f - 1.0f;
            if (std::abs(p) < kPanSnap) p = 0.0f;
            s.panReady = true;
            s.newPan = p;
        }
        return;
    }
    if (v.hasTrack && !v.midi) {
        if (at(g.audioDevice)) { s.audioDeviceReady = true; return; }
        if (at(g.monitor)) { s.monitorReady = true; return; }
        if (at(g.offDown) || at(g.offUp)) {   // a step of 1 ms, Shift: 10 ms
            s.offsetReady = true;
            s.offsetDelta = (at(g.offUp) ? 1 : -1) * (mouse.shiftHeld ? 10 : 1);
            return;
        }
        if (at(g.offValue)) { s.offsetReady = true; s.offsetAuto = true; return; }   // a click on the number: the app's value
        for (int i = 0; i < 3; ++i) {
            if (!at(g.audioIn[static_cast<std::size_t>(i)])) continue;
            if (v.audioInput != i) { s.audioInputReady = true; s.newAudioInput = i; }
            return;
        }
    }
    if (v.hasTrack && v.midi) {
        if (at(g.midiSource)) { s.midiSourceReady = true; return; }
        if (at(g.chDown) || at(g.chUp)) {
            s.midiChannelReady = true;
            s.midiChannelDelta = at(g.chUp) ? 1 : -1;
            return;
        }
        if (at(g.chValue)) {   // a click on the number: back to every channel
            if (v.midiChannel != 0) { s.midiChannelReady = true; s.midiChannelDelta = -v.midiChannel; }
            return;
        }
    }
    for (int i = 0; i < 4; ++i) {
        const auto k = static_cast<std::size_t>(i);
        if (at(g.synthWave[k])) {
            if (v.synthWave != i) { s.synthWaveReady = true; s.newSynthWave = i; }
            return;
        }
        if (at(g.synthAdsr[k])) {
            s.drag = 5 + i;
            s.dragTrack = v.track;
            s.dragFrom = v.synth[k];
            const RectPx r = g.synthAdsr[k];
            s.synthAdsrReady = true;
            s.synthIdx = i;
            s.newSynthValue = synthPosToValue(i, r.w > 0.0f ? (mouse.x - r.x) / r.w : 0.0f);
            return;
        }
    }
    if (at(g.addSend) && mode.addSendOk) { s.addSendReady = true; return; }
    if (at(g.addBus) && mode.addBusOk) { s.addBusReady = true; return; }
    for (std::size_t i = 0; i < kSends; ++i) {
        const int idx = static_cast<int>(i);
        if (at(g.send[i].level)) {
            s.drag = 3;
            s.dragSend = idx;
            s.dragTrack = v.track;
            s.dragFrom = v.sends[i].level;
            const RectPx r = g.send[i].level;
            s.sendLevelReady = true;
            s.sendIdx = idx;
            s.newSendLevel = r.w > 0.0f ? std::clamp((mouse.x - r.x) / r.w, 0.0f, 1.0f) : 0.0f;
            return;
        }
        if (at(g.send[i].on)) { s.sendEditReady = true; s.sendEditIdx = idx; s.sendEditKind = 0; return; }
        if (at(g.send[i].bus)) { s.sendEditReady = true; s.sendEditIdx = idx; s.sendEditKind = 1; return; }
        if (at(g.send[i].pre)) { s.sendEditReady = true; s.sendEditIdx = idx; s.sendEditKind = 2; return; }
    }
    if (at(g.mute)) { s.muteReady = true; return; }
    if (at(g.solo)) { s.soloReady = true; return; }

    if (!v.hasClip) return;
    if (v.clipMidi) {
        // [-] / [+]: one semitone, or an octave with Shift held
        if (at(g.transDown) || at(g.transUp)) {
            s.transposeReady = true;
            s.transposeDelta = (at(g.transUp) ? 1 : -1) * (mouse.shiftHeld ? 12 : 1);
            return;
        }
        if (at(g.btnA) && v.uses > 1) s.uniqueReady = true;
        else if (at(g.btnB)) s.duplicateReady = true;
    } else {
        if (at(g.clipGain)) {
            s.drag = 4;
            s.dragTrack = v.track;
            s.dragFrom = v.clipGain;
            s.clipGainReady = true;
            const RectPx r = g.clipGain;
            s.newClipGain = posToGain(r.w > 0.0f ? (mouse.x - r.x) / r.w : 0.0f);
            return;
        }
        for (int i = 0; i < 4; ++i) {
            if (at(g.field[static_cast<std::size_t>(i)])) { beginEdit(s, i + 1); return; }
        }
        if (at(g.btnA)) s.duplicateReady = true;
    }
}

void InspectorWidget::render(QuadBatch& batch, const InspectorState& s, const FontAtlas& font,
                             std::vector<GlyphQuadPx>& glyphScratch, RectPx body, int viewportW, int viewportH,
                             ScissorGuard::GlEnableFn glEnableFn, ScissorGuard::GlDisableFn glDisableFn,
                             ScissorGuard::GlScissorFn glScissorFn) const noexcept {
    if (viewportW <= 0 || viewportH <= 0 || !visible(body)) return;
    const InspectorView& v = s.view;
    const Mode mode = modeOf(s);
    const float scroll = std::clamp(s.scrollY, 0.0f, maxScroll(body, mode));
    const Geo g = geo(body, mode, scroll);

    drawClippedRegion(batch, body, viewportW, viewportH, glEnableFn, glDisableFn, glScissorFn,
        [&](QuadBatch& b) noexcept {
            const Painter paint{b, viewportW, viewportH};
            const TextPainter words{paint, font, glyphScratch};
            const float lineH = font.ascent() - font.descent();
            paint.fill(body, body, theme::kPaper);

            const auto label = [&](RectPx box, const char* text) {
                words.text(text, body.x + kPad, box.y + (box.h - lineH) * 0.5f, body, theme::kSoft);
            };
            const auto textBox = [&](RectPx box, const std::string& text, bool editing, bool enabled) {
                paint.fill(box, body, theme::kPaper);
                paint.outline(box, body, enabled ? theme::kInk : theme::kSoft);
                const RectPx inner{box.x + 1.0f, box.y, std::max(0.0f, box.w - 2.0f), box.h};
                const float x0 = box.x + 4.0f;
                const float ty = box.y + (box.h - lineH) * 0.5f;
                if (editing) {
                    const std::size_t lo = std::min(s.editCursor, s.editAnchor), hi = std::max(s.editCursor, s.editAnchor);
                    const float a = font.measureTextWidth(text.substr(0, std::min(lo, text.size())).c_str());
                    const float c = font.measureTextWidth(text.substr(0, std::min(hi, text.size())).c_str());
                    if (hi > lo) paint.fill(RectPx{x0 + a, box.y + 2.0f, c - a, box.h - 4.0f}, inner, theme::kGrid);
                    words.text(text.c_str(), x0, ty, inner, theme::kInk);
                    const float cx = x0 + font.measureTextWidth(text.substr(0, std::min(s.editCursor, text.size())).c_str());
                    paint.vLine(std::floor(cx), box.y + 2.0f, box.h - 4.0f, inner, theme::kInk);
                } else {
                    words.text(text.c_str(), x0, ty, inner, enabled ? theme::kInk : theme::kSoft);
                }
            };
            const auto button = [&](RectPx r, const char* text, bool on, bool enabled) {
                if (on) paint.fill(r, body, theme::kInk);
                paint.outline(r, body, enabled ? theme::kInk : theme::kSoft);
                words.centred(text, r, body, on ? theme::kPaper : (enabled ? theme::kInk : theme::kSoft));
            };

            const auto drawTrack = [&](const Geo& g) {
            label(g.name, "Name");
            textBox(g.name, s.editField == InspectorState::Name ? s.editText : v.trackName,
                    s.editField == InspectorState::Name, true);

            label(g.swatch[0], "Colour");
            for (std::size_t i = 0; i < g.swatch.size(); ++i) {
                const RectPx r = g.swatch[i];
                if (i == 0) {
                    paint.fill(r, body, theme::kPaper);
                    paint.hLine(r.x, r.y + r.h * 0.5f, r.w, body, theme::kSoft);   // "none": a bare box with a dash
                } else {
                    paint.fill(r, body, kTrackColours[i]);
                }
                paint.outline(r, body, v.colour == i ? theme::kInk : theme::kGrid);
                if (v.colour == i) paint.outline(RectPx{r.x + 1.0f, r.y + 1.0f, r.w - 2.0f, r.h - 2.0f}, body, theme::kInk);
            }

            char line[64];
            std::snprintf(line, sizeof line, "%s - %d clip%s", v.midi ? "MIDI track" : "Audio track", v.clipCount,
                          v.clipCount == 1 ? "" : "s");
            words.text(line, g.type.x, g.type.y, body, theme::kSoft);

            // Volume and pan: a bar filled to the value, the number on top.
            label(g.vol, "Volume");
            paint.outline(g.vol, body, theme::kInk);
            const float gv = std::clamp(v.gain, 0.0f, 1.0f);
            paint.fill(RectPx{g.vol.x + 1.0f, g.vol.y + 1.0f, (g.vol.w - 2.0f) * gv, g.vol.h - 2.0f}, body, theme::kGrid);
            std::snprintf(line, sizeof line, "%d%%", static_cast<int>(std::lround(gv * 100.0f)));
            words.centred(line, g.vol, body, theme::kInk);

            label(g.pan, "Pan");
            paint.outline(g.pan, body, theme::kInk);
            const float pv = std::clamp(v.pan, -1.0f, 1.0f);
            const float mid = g.pan.x + g.pan.w * 0.5f;
            const float edge = g.pan.x + g.pan.w * (pv * 0.5f + 0.5f);
            // (the bar stays inside the border: at full left or right it stops one pixel short)
            const float lo = std::clamp(std::min(mid, edge), g.pan.x + 1.0f, g.pan.x + g.pan.w - 1.0f);
            const float hi = std::clamp(std::max(mid, edge), g.pan.x + 1.0f, g.pan.x + g.pan.w - 1.0f);
            paint.fill(RectPx{lo, g.pan.y + 1.0f, hi - lo, g.pan.h - 2.0f}, body, theme::kGrid);
            paint.vLine(std::floor(mid), g.pan.y + 1.0f, g.pan.h - 2.0f, body, theme::kInk);
            words.centred(panText(pv).c_str() + 5, g.pan, body, theme::kInk);   // skip the "Pan  " prefix

            button(g.mute, "M", v.mute, true);
            button(g.solo, "S", v.solo, true);

            words.text("Input", g.inputTitle.x, g.inputTitle.y, body, theme::kSoft);
            if (v.midi) {
                button(g.midiSource, fitTextEllipsis(font, v.midiSource.c_str(), g.midiSource.w - 8.0f).c_str(), false, true);
                button(g.chDown, "-", false, v.midiChannel > 0);
                button(g.chUp, "+", false, v.midiChannel < 16);
                paint.outline(g.chValue, body, theme::kInk);
                const std::string ch = v.midiChannel == 0 ? "Channel: all" : "Channel: " + std::to_string(v.midiChannel);
                words.centred(ch.c_str(), g.chValue, body, theme::kInk);
            } else {
                const char* ins[3] = {"Both", "Left", "Right"};
                for (std::size_t i = 0; i < 3; ++i) button(g.audioIn[i], ins[i], v.audioInput == static_cast<int>(i), true);
                button(g.audioDevice, fitTextEllipsis(font, v.audioDevice.c_str(), g.audioDevice.w - 8.0f).c_str(), false, true);
                button(g.monitor, fitTextEllipsis(font, v.monitor ? "Monitor: on (headphones)" : "Monitor: off", g.monitor.w - 8.0f).c_str(), v.monitor, true);
                button(g.offDown, "-", false, true);
                button(g.offUp, "+", false, true);
                paint.outline(g.offValue, body, theme::kInk);
                words.centred(fitTextEllipsis(font, v.offsetText.c_str(), g.offValue.w - 6.0f).c_str(), g.offValue, body, theme::kInk);
            }

            if (v.midi) {   // the synth of this track
                words.text("Synth", g.synthTitle.x, g.synthTitle.y, body, theme::kSoft);
                const char* waves[4] = {"Sine", "Saw", "Sqr", "Tri"};
                for (std::size_t i = 0; i < 4; ++i) button(g.synthWave[i], waves[i], v.synthWave == static_cast<int>(i), true);
                const char* names[4] = {"Attack", "Decay", "Sustain", "Release"};
                for (int i = 0; i < 4; ++i) {
                    const RectPx r = g.synthAdsr[static_cast<std::size_t>(i)];
                    const float value = v.synth[static_cast<std::size_t>(i)];
                    label(r, names[i]);
                    paint.outline(r, body, theme::kInk);
                    paint.fill(RectPx{r.x + 1.0f, r.y + 1.0f, (r.w - 2.0f) * synthValueToPos(i, value), r.h - 2.0f}, body, theme::kGrid);
                    words.centred(synthText(i, value).c_str(), r, body, theme::kInk);
                }
            }
            };
            const auto drawClip = [&](const Geo& g) {
            words.text(v.clipName.c_str(), g.clipName.x, g.clipName.y, RectPx{g.clipName.x, g.clipName.y, g.clipName.w, g.clipName.h}, theme::kInk);
            words.text(v.clipInfo.c_str(), g.clipInfo.x, g.clipInfo.y, RectPx{g.clipInfo.x, g.clipInfo.y, g.clipInfo.w, g.clipInfo.h}, theme::kSoft);
            if (v.clipMidi) {
                label(g.transValue, "Transpose");
                button(g.transDown, "-", false, v.clipTranspose > -kMaxTranspose);
                button(g.transUp, "+", false, v.clipTranspose < kMaxTranspose);
                paint.outline(g.transValue, body, theme::kInk);
                char shown[16];
                std::snprintf(shown, sizeof shown, "%+d st", v.clipTranspose);
                words.centred(shown, g.transValue, body, theme::kInk);
                button(g.btnA, "Make unique", false, v.uses > 1);
                button(g.btnB, "Duplicate", false, true);
            } else {
                label(g.clipGain, "Gain");
                if (s.editField == InspectorState::ClipGain) {   // typing a value in dB
                    textBox(g.clipGain, s.editText, true, true);
                    words.text("dB", g.clipGain.x + g.clipGain.w - 16.0f, g.clipGain.y + (g.clipGain.h - lineH) * 0.5f,
                               g.clipGain, theme::kSoft);
                } else {
                    paint.outline(g.clipGain, body, theme::kInk);
                    const float gp = gainToPos(v.clipGain);
                    paint.fill(RectPx{g.clipGain.x + 1.0f, g.clipGain.y + 1.0f, (g.clipGain.w - 2.0f) * gp, g.clipGain.h - 2.0f},
                               body, theme::kGrid);
                    const float zeroX = g.clipGain.x + 1.0f + (g.clipGain.w - 2.0f) * gainToPos(1.0f);
                    paint.vLine(std::floor(zeroX), g.clipGain.y + 1.0f, g.clipGain.h - 2.0f, body, theme::kSoft);   // 0 dB mark
                    words.centred(gainText(v.clipGain).c_str(), g.clipGain, body, theme::kInk);
                }
                static const char* const kNames[4] = {"Start", "Length", "Fade in", "Fade out"};
                for (int i = 0; i < 4; ++i) {
                    const RectPx f = g.field[static_cast<std::size_t>(i)];
                    const bool editing = s.editField == i + 1;
                    label(f, kNames[i]);
                    textBox(f, editing ? s.editText : numberText(v.seconds[static_cast<std::size_t>(i)]), editing, true);
                    words.text("s", f.x + f.w - 10.0f, f.y + (f.h - lineH) * 0.5f, f, theme::kSoft);   // the unit: seconds
                }
                button(g.btnA, "Duplicate", false, true);
            }
            };

            // A thin bar on the right edge when the content is taller than the panel.
            const float most = maxScroll(body, mode);
            if (most > 0.0f) {
                const float viewH = body.h - kTabH;   // the scrollbar belongs to the part under the tabs
                const float total = viewH + most;
                const float len = std::max(12.0f, viewH * viewH / total);
                const float top = body.y + kTabH + (viewH - len) * (scroll / most);
                paint.fill(RectPx{body.x + body.w - kScrollbarW, top, kScrollbarW - 1.0f, len}, body, theme::kSoft);
            }

            if (mode.tab == SecTrack) {
                if (!v.hasTrack) {
                    words.text("No track selected.", g.noTrack.x, g.noTrack.y, body, theme::kSoft);
                } else {
                    drawTrack(g);
                }
            }

            if (mode.tab == SecSends) {
                if (!v.hasTrack) {
                    words.text("No track selected.", g.noSends.x, g.noSends.y, body, theme::kSoft);
                } else {
                    for (std::size_t i = 0; i < static_cast<std::size_t>(mode.sendSlots); ++i) {
                        const InspectorView::Send& sd = v.sends[i];
                        const auto& row = g.send[i];
                        char txt[24];
                        std::snprintf(txt, sizeof txt, "%zu", i + 1);
                        button(row.on, txt, sd.enabled, true);
                        const int busIdx = std::clamp(sd.bus, 0, 15);
                        const std::string busText = fitTextEllipsis(font, v.busName[busIdx][0] != '\0' ? v.busName[busIdx] : "Bus",
                                                                    row.bus.w - 8.0f);   // a long name must not spill out of its button
                        button(row.bus, busText.c_str(), false, sd.enabled);
                        button(row.pre, sd.pre ? "Pre" : "Post", false, sd.enabled);
                        paint.outline(row.level, body, sd.enabled ? theme::kInk : theme::kSoft);
                        const float lv = std::clamp(sd.level, 0.0f, 1.0f);
                        paint.fill(RectPx{row.level.x + 1.0f, row.level.y + 1.0f, (row.level.w - 2.0f) * lv, row.level.h - 2.0f},
                                   body, theme::kGrid);
                        std::snprintf(txt, sizeof txt, "%d%%", static_cast<int>(std::lround(lv * 100.0f)));
                        words.centred(txt, row.level, body, sd.enabled ? theme::kInk : theme::kSoft);
                    }
                    button(g.addSend, "+ Send", false, mode.addSendOk);
                    char busBtn[32];   // "+ Bus 5/16": how many buses there are, and the most there can be
                    std::snprintf(busBtn, sizeof busBtn, "+ Bus %d/%d", v.buses, kBuses);
                    if (font.measureTextWidth(busBtn) > g.addBus.w - 8.0f) std::snprintf(busBtn, sizeof busBtn, "+ Bus %d", v.buses);   // narrow panel: just the count
                    button(g.addBus, fitTextEllipsis(font, busBtn, g.addBus.w - 8.0f).c_str(), false, mode.addBusOk);
                }
            }

            if (mode.tab == SecFx) {
                button(g.fxTarget, fitTextEllipsis(font, v.fxTargetName, g.fxTarget.w - 8.0f).c_str(), false, true);
                if (!v.fxAvailable) {
                    words.text("No track selected.", g.noFx.x, g.noFx.y, body, theme::kSoft);
                } else if (mode.fxPicking) {
                    const std::size_t all = v.fxPlugins != nullptr ? v.fxPlugins->size() : 0;
                    char hint[64];
                    if (all == 0) std::snprintf(hint, sizeof hint, "No CLAP effects found.");
                    else if (mode.pickTotal == 0) std::snprintf(hint, sizeof hint, "No match in %zu plugins.", all);
                    else if (mode.pickTotal > mode.pickCount) std::snprintf(hint, sizeof hint, "%d of %d: type to narrow", mode.pickCount, mode.pickTotal);
                    else std::snprintf(hint, sizeof hint, "%d plugin%s", mode.pickTotal, mode.pickTotal == 1 ? "" : "s");
                    words.text(hint, g.pickHint.x, g.pickHint.y, body, theme::kSoft);
                    textBox(g.pickFilter, s.editField == InspectorState::Filter ? s.editText : s.fxFilter,
                            s.editField == InspectorState::Filter, true);
                    for (int i = 0; i < mode.pickCount; ++i) {
                        const RectPx r = g.pick[static_cast<std::size_t>(i)];
                        const std::string& label = (*v.fxPlugins)[static_cast<std::size_t>(mode.pickIdx[static_cast<std::size_t>(i)])];
                        button(r, fitTextEllipsis(font, label.c_str(), r.w - 8.0f).c_str(), false, true);
                    }
                    button(g.pickCancel, "Cancel", false, true);
                } else {
                    for (std::size_t i = 0; i < InspectorView::kFxSlots; ++i) {
                        const InspectorView::FxSlot& fx = v.fx[i];
                        if (!fx.used) continue;
                        const auto& row = g.fx[i];
                        const ColorRgb ink = fx.bypassed ? theme::kSoft : theme::kInk;
                        button(row.on, "On", !fx.bypassed, true);
                        if (static_cast<int>(i) == FxPanelWidget::selected(v, s.fxSel)) paint.fill(row.name, body, theme::kGrid);
                        words.text(fx.name, row.name.x + 2.0f, row.name.y + (row.name.h - lineH) * 0.5f, row.name, ink);
                        button(row.up, "^", false, mode.fxUp[i]);
                        button(row.down, "v", false, mode.fxDown[i]);
                        button(row.remove, "x", false, true);
                        if (mode.fxGui[i]) button(row.open, fx.guiOpen ? "Close window" : "Open window", fx.guiOpen, true);
                        if (mode.fxSc[i]) {
                            char text[32];
                            std::snprintf(text, sizeof text, "Sidechain: %s", fx.sidechainName);
                            button(row.sidechain, text, false, true);
                        }
                        for (int p = 0; p < mode.fxParams[i]; ++p) {
                            const RectPx r = row.param[static_cast<std::size_t>(p)];
                            const InspectorView::FxParam& fp = fx.params[static_cast<std::size_t>(p)];
                            paint.outline(r, body, ink);
                            if (!fp.choice) {
                                paint.fill(RectPx{r.x + 1.0f, r.y + 1.0f, (r.w - 2.0f) * std::clamp(fp.norm, 0.0f, 1.0f), r.h - 2.0f},
                                           body, theme::kGrid);
                            }
                            const float ty = r.y + (r.h - lineH) * 0.5f;
                            words.text(fp.name, r.x + 4.0f, ty, r, ink);
                            words.text(fp.text, r.x + r.w - 4.0f - font.measureTextWidth(fp.text), ty, r, ink);
                            if (fp.driven) {   // a lane drives it: a red square, hollow when a hand move took it
                                const RectPx sq{r.x + r.w - 6.0f, r.y + 1.0f, 5.0f, 5.0f};
                                if (!fp.handed) { paint.fill(sq, body, theme::kLoud); }
                                else { paint.outline(sq, body, theme::kLoud); }
                            }
                        }
                    }
                    // (the order is FxType: Delay = 0, Filter = 1)
                    button(g.fxAdd[0], "+ Delay", false, mode.fxAddOk);
                    button(g.fxAdd[1], "+ Filter", false, mode.fxAddOk);
                    button(g.fxAddPlugin, "+ Plugin...", false, mode.fxAddOk);
                }
            }

            if (mode.tab == SecClip) {
                if (!v.hasClip) {
                    words.text("No clip selected.", g.clipName.x, g.clipName.y, body, theme::kSoft);
                } else {
                    drawClip(g);
                }
            }

            // The tab row, drawn last so scrolled content slides under it. Same look as the browser's tabs.
            static const char* const kTabNames[kSectionCount] = {"TRACK", "SENDS", "CLIP", "FX"};
            paint.fill(RectPx{body.x, body.y, body.w, kTabH}, body, theme::kPaper);
            for (std::size_t i = 0; i < kSectionCount; ++i) {
                const bool on = mode.tab == static_cast<int>(i);
                if (on) paint.fill(g.tab[i], body, theme::kInk);
                paint.outline(g.tab[i], body, theme::kInk);
                words.centred(kTabNames[i], g.tab[i], body, on ? theme::kPaper : theme::kInk);
            }
        });
}

} // namespace aura::ui
