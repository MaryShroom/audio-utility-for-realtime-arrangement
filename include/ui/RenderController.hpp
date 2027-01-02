#pragma once

// Render to WAV from the UI. The audio engine is stopped while it runs: the job drives the live mixer a slice
// per frame on the UI thread, so nothing else may touch the mixer while active() (main() blocks input).

#include "AudioEngine.hpp"
#include "Mixer.hpp"
#include "OfflineRenderer.hpp"
#include "Transport.hpp"
#include "ui/BrowserWidget.hpp"
#include "ui/ProjectController.hpp"
#include "ui/Toast.hpp"

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>

namespace aura::ui {

// Everything the controller works on. All of it must outlive the controller.
struct RenderContext {
    Mixer& mixer;
    MidiPatternStore& patterns;
    Transport& transport;   // the live clock
    AudioEngine& engine;
    ProjectController& project;
    BrowserState& browser;
    ToastState& toasts;
};

class RenderController {
public:
    // periodFrames: the engine's period, so the mixer's buffers stay as they are.
    RenderController(const RenderContext& context, std::size_t periodFrames)
        : ctx_(context), periodFrames_(periodFrames) {}

    [[nodiscard]] bool active() const noexcept { return job_ != nullptr; }
    [[nodiscard]] float progress() const noexcept { return job_ ? job_->fraction() : -1.0f; }   // -1: not rendering

    void toggle();    // starts a render, or cancels the one running
    void step();      // once a frame
    void abandon();   // on quit: drops a running render without bringing the live audio back

private:
    void restoreLiveAudio();

    RenderContext ctx_;
    std::size_t periodFrames_;
    std::unique_ptr<OfflineRenderJob> job_;
    Transport renderTransport_;                  // the clock the MIDI tracks read during a render
    std::atomic<float> renderMasterGain_{1.0f};  // the master fader during a render (see toggle)
    std::string fileName_;                       // shown in the messages
};

}  // namespace aura::ui
