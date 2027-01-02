#include "ui/ProjectController.hpp"

#include "AuraVersion.hpp"

#include <iostream>
#include <system_error>

namespace aura::ui {

std::string ProjectController::dir() const {
    return path_.empty() ? ctx_.browser.root : std::filesystem::path(path_).parent_path().string();
}

ProjectSession ProjectController::capture(std::size_t* skipped) const {
    const ProjectLoopData loop{ctx_.timeline.hasLoop, ctx_.timeline.loopOn,
                               ctx_.timeline.loopStartBeat, ctx_.timeline.loopEndBeat};
    ProjectSession session = captureProject(ctx_.mixer, ctx_.patterns, ctx_.transport, ctx_.audioPool,
                                            ctx_.engine.sampleRate(), loop, name_, dir(), skipped);
    session.autoRecord = ctx_.timeline.autoRecord;
    return session;
}

void ProjectController::showTitle() {
    const std::string label = path_.empty() ? "untitled" : std::filesystem::path(path_).filename().string();
    ctx_.window.setTitle(label + (dirty_ ? "*" : "") + " - AURA v" + std::string(aura::versionString()));
}

void ProjectController::markSaved() {
    savedJson_ = projectToJson(capture());
    dirty_ = false;
    showTitle();
}

void ProjectController::noteUnsaved(const ProjectSession& session) {
    const bool dirty = projectToJson(session) != savedJson_;
    if (dirty == dirty_) return;
    dirty_ = dirty;
    showTitle();   // tick() only redraws it when the flag changes
}

// Writes the project to `target`. On failure nothing about the project changes.
bool ProjectController::saveTo(const std::filesystem::path& target) {
    const std::string oldPath = path_, oldName = name_;
    path_ = target.string();
    name_ = target.stem().string();
    std::size_t skipped = 0;
    const ProjectSession session = capture(&skipped);
    const ProjectSaveResult saved = saveProjectToFile(session, path_);
    if (saved) {
        savedJson_ = projectToJson(session);
        dirty_ = false;
        showTitle();
        ctx_.toasts.push("Saved " + target.filename().string() +
                         (skipped > 0 ? " (" + std::to_string(skipped) + " clip(s) could not be saved)" : ""),
                         skipped > 0 ? ToastLevel::Warning : ToastLevel::Info);
        BrowserWidget::rescan(ctx_.browser);
        return true;
    }
    path_ = oldPath;
    name_ = oldName;
    ctx_.toasts.push("Could not save: " + saved.error, ToastLevel::Error);
    return false;
}

void ProjectController::save() {
    namespace fs = std::filesystem;
    fs::path target = path_;
    if (target.empty()) {   // first save: untitled.aura in the browser's folder, never over an existing file
        const fs::path base = ctx_.browser.root.empty() ? fs::path(".") : fs::path(ctx_.browser.root);
        target = fs::absolute(base / "untitled.aura");
        std::error_code ec;
        for (int n = 2; fs::exists(target, ec) && n < 1000; ++n) {
            target = fs::absolute(base / ("untitled " + std::to_string(n) + ".aura"));
        }
    }
    (void)saveTo(target);
}

void ProjectController::saveAs(ProjectDialogState& dialog) {
    namespace fs = std::filesystem;
    if (dialog.mode != ProjectDialogState::Mode::SaveAs || !dialog.saveReady) return;
    dialog.saveReady = false;
    std::string name = dialog.text;
    while (!name.empty() && name.back() == ' ') name.pop_back();
    while (!name.empty() && name.front() == ' ') name.erase(name.begin());
    if (name.size() > 5 && name.compare(name.size() - 5, 5, ".aura") == 0) name.resize(name.size() - 5);
    if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos) {
        dialog.error = "Type a name without / in it.";
        return;
    }
    const fs::path target = fs::absolute(fs::path(dialog.dir) / (name + ".aura"));
    std::error_code ec;
    const bool exists = fs::exists(target, ec);
    const bool sameFile = exists && !path_.empty() && fs::equivalent(target, path_, ec);
    if (exists && !sameFile && !(dialog.overwriteAsk && dialog.askedName == name)) {
        dialog.overwriteAsk = true;   // ask once: Enter again replaces it
        dialog.askedName = name;
        dialog.error = name + ".aura exists. Press Enter again to replace it.";
    } else if (saveTo(target)) {
        ProjectDialog::close(dialog);
    }
}

void ProjectController::requestOpen(const std::string& requested, const std::function<void()>& beforeOpen,
                                    const std::function<void(const OpenProjectResult&)>& afterOpen) {
    const std::string path = requested;   // a copy: `requested` may point into the browser's state
    std::cerr << "AURA: opening " << path << "\n";
    const std::string name = std::filesystem::path(path).filename().string();
    const bool dirty = projectToJson(capture()) != savedJson_;
    if (dirty && pendingOpen_ != path) {
        // Opening replaces everything: ask once (the same double-click again confirms).
        pendingOpen_ = path;
        pendingOpenSec_ = 6.0f;
        ctx_.toasts.push("Unsaved changes. Open " + name + " again (double-click it, or Ctrl+O) to discard them, or press Ctrl+S first.", ToastLevel::Warning);
        return;
    }
    pendingOpen_.clear();
    beforeOpen();
    AudioEngine& engine = ctx_.engine;
    const OpenProjectResult opened = openProject(
        path, ctx_.mixer, ctx_.patterns, ctx_.transport, ctx_.audioPool, engine.sampleRate(),
        [&engine]() { engine.stop(); }, [&engine]() { engine.start(); });
    if (!opened.ok) {
        std::cerr << "AURA: could not open: " << opened.error << "\n";
        ctx_.toasts.push(opened.error, ToastLevel::Error);
        return;
    }
    afterOpen(opened);   // before markSaved(): it restores the loop and autoRecord, which are part of the project
    path_ = path;
    name_ = std::filesystem::path(path).stem().string();
    markSaved();
    ctx_.toasts.push("Opened " + name + (opened.warning.empty() ? "" : ": " + opened.warning),
                     opened.warning.empty() ? ToastLevel::Info : ToastLevel::Warning);
}

void ProjectController::tick(float dtSec, bool canCheck) {
    if (quitConfirmSec_ > 0.0f) quitConfirmSec_ -= dtSec;
    // The title shows "*" while there are unsaved changes. Looked at every second or so (building the
    // project description costs a little), and not in the middle of a drag, a render or the Save/Open box.
    dirtyCheckSec_ -= dtSec;
    if (dirtyCheckSec_ <= 0.0f && canCheck) {
        dirtyCheckSec_ = 1.5f;
        const bool dirty = projectToJson(capture()) != savedJson_;
        if (dirty != dirty_) {
            dirty_ = dirty;
            showTitle();
        }
    }
    if (pendingOpenSec_ > 0.0f) {
        pendingOpenSec_ -= dtSec;
        if (pendingOpenSec_ <= 0.0f) pendingOpen_.clear();
    }
}

bool ProjectController::confirmClose(bool rendering) {
    const bool unsaved = rendering ? dirty_ : projectToJson(capture()) != savedJson_;
    if (quitConfirmSec_ > 0.0f || !unsaved) return true;
    quitConfirmSec_ = 6.0f;
    ctx_.window.cancelClose();
    ctx_.toasts.push("Unsaved changes. Close the window again to quit without saving, or press Ctrl+S first.",
                     ToastLevel::Warning, 6.0f);
    return false;
}

}  // namespace aura::ui
