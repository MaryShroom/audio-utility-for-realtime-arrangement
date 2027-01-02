#pragma once

// The project file as the UI sees it: path and name, what was last saved, and Save / Save As / Open / the
// unsaved-changes warnings. UI thread only. main() keeps the dialog box and resets its own state after an open.

#include "AudioEngine.hpp"
#include "ProjectIO.hpp"
#include "ui/BrowserWidget.hpp"
#include "ui/ProjectDialog.hpp"
#include "ui/TimelineWidget.hpp"
#include "ui/Toast.hpp"
#include "ui/UiWindow.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>

namespace aura::ui {

// Everything the controller works on. All of it must outlive the controller.
struct ProjectContext {
    Mixer& mixer;
    MidiPatternStore& patterns;
    Transport& transport;
    AudioPool& audioPool;
    AudioEngine& engine;
    TimelineState& timeline;
    BrowserState& browser;
    ToastState& toasts;
    UiWindow& window;
};

class ProjectController {
public:
    explicit ProjectController(const ProjectContext& context) : ctx_(context) {}

    [[nodiscard]] const std::string& path() const noexcept { return path_; }   // empty = not saved yet
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] std::string dir() const;   // the project's folder, else the browser's

    [[nodiscard]] ProjectSession capture(std::size_t* skipped = nullptr) const;
    // What is open now counts as saved; also sets the window title.
    void markSaved();
    // Compare a captured session with the saved one, for a close while the live mixer is busy rendering.
    void noteUnsaved(const ProjectSession& session);

    void save();   // Ctrl+S
    void saveAs(ProjectDialogState& dialog);   // acts on dialog.saveReady
    // Replaces the project with the file at `path`; with unsaved changes the first request only warns.
    // beforeOpen runs just before the tracks are replaced, afterOpen when that succeeded.
    void requestOpen(const std::string& path, const std::function<void()>& beforeOpen,
                     const std::function<void(const OpenProjectResult&)>& afterOpen);

    // Once a frame: runs the warning timers and, if canCheck, refreshes the "*" in the title.
    void tick(float dtSec, bool canCheck);
    // The window was asked to close. True: quit now. False: warned and kept open.
    [[nodiscard]] bool confirmClose(bool rendering);

private:
    [[nodiscard]] bool saveTo(const std::filesystem::path& target);
    void showTitle();

    ProjectContext ctx_;
    std::string path_;
    std::string name_ = "Untitled";
    std::string savedJson_;
    std::string pendingOpen_;        // a project the user asked to open while there were unsaved changes
    float pendingOpenSec_ = 0.0f;
    bool dirty_ = false;             // changed since the last save / open (title "*")
    float dirtyCheckSec_ = 0.0f;
    float quitConfirmSec_ = 0.0f;    // closing again within this time quits
};

}  // namespace aura::ui
