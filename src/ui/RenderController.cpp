#include "ui/RenderController.hpp"

#include <filesystem>
#include <system_error>

namespace aura::ui {

void RenderController::restoreLiveAudio() {
    ctx_.mixer.setMidiSource(&ctx_.patterns, &ctx_.transport);
    ctx_.mixer.silenceMidiTracks();   // engine is stopped: safe
    ctx_.mixer.prepare(periodFrames_, static_cast<double>(ctx_.engine.sampleRate()));
    ctx_.mixer.attachMasterGain(ctx_.engine.masterGainAtomic());   // (the master lane may move the fader again)
    ctx_.engine.start();
}

void RenderController::toggle() {
    namespace fs = std::filesystem;
    if (job_) {   // the button is "cancel" while it runs
        job_->cancel();
        job_.reset();
        restoreLiveAudio();
        ctx_.toasts.push("Render cancelled.");
        return;
    }
    const ProjectController& project = ctx_.project;
    std::size_t skipped = 0;
    const ProjectSession session = project.capture(&skipped);
    ctx_.project.noteUnsaved(session);   // for a close during the render
    // Next to the project file (or in the browser's folder), never over an existing file.
    const fs::path base = !project.path().empty() ? fs::path(project.path()).parent_path()
                        : (ctx_.browser.root.empty() ? fs::path(".") : fs::path(ctx_.browser.root));
    fs::path target = fs::absolute(base / (project.name() + " render.wav"));
    std::error_code ec;
    for (int n = 2; fs::exists(target, ec) && n < 1000; ++n) {
        target = fs::absolute(base / (project.name() + " render " + std::to_string(n) + ".wav"));
    }
    OfflineRenderConfig cfg;
    cfg.outputWavPath = target.string();
    cfg.sampleRate = ctx_.engine.sampleRate();
    cfg.periodFrames = periodFrames_;
    cfg.tailFrames = ctx_.engine.sampleRate();   // one second for the release of the last notes
    cfg.renderSynth = false;                     // the old single-synth path; MIDI tracks render in the mixer
    cfg.renderMetronome = false;

    ctx_.transport.stop();
    ctx_.engine.stop();
    ctx_.mixer.silenceMidiTracks();
    // The render uses the master fader too: a copy of its level that the master lane drives (the live fader stays as it is).
    renderMasterGain_.store(ctx_.engine.masterGain(), std::memory_order_release);
    ctx_.mixer.attachMasterGain(&renderMasterGain_);
    cfg.masterGain = &renderMasterGain_;
    ctx_.mixer.setMidiSource(&ctx_.patterns, &renderTransport_);
    auto job = std::make_unique<OfflineRenderJob>();
    if (!job->start(session, ctx_.mixer, cfg, &renderTransport_)) {
        restoreLiveAudio();
        ctx_.toasts.push("Could not render: " + job->error(), ToastLevel::Error);
        return;
    }
    job_ = std::move(job);
    fileName_ = target.filename().string();
    ctx_.toasts.push("Rendering " + fileName_ + "... click Render again to cancel.", ToastLevel::Info, 5.0f);
    if (skipped > 0) {
        ctx_.toasts.push(std::to_string(skipped) + " clip(s) could not be included.", ToastLevel::Warning);
    }
}

void RenderController::step() {
    if (!job_ || job_->step(0.008)) return;
    // Finished: put the live audio back, say how it went.
    const bool ok = job_->ok();
    const std::string err = job_->error();
    job_.reset();
    restoreLiveAudio();
    if (ok) ctx_.toasts.push("Rendered " + fileName_, ToastLevel::Info, 6.0f);
    else ctx_.toasts.push("Render failed: " + err, ToastLevel::Error);
    BrowserWidget::rescan(ctx_.browser);
}

void RenderController::abandon() {
    if (job_) job_->cancel();   // no half file left behind
}

}  // namespace aura::ui
