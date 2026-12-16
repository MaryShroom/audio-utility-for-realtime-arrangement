#pragma once

#include "AudioEngine.hpp"
#include "Mixer.hpp"
#include "UndoStack.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>

// Adds a track to the end of the mixer (Add audio / Add MIDI / Duplicate). Undo takes that track
// out again but does not destroy it: the command keeps the very same MixerTrack object, so other
// commands in the history that point at it (clip edits, rename, colour) stay valid, and redo puts
// the same object back with its clips, gain and so on.
//
// Taking a track out needs the audio thread to be away from it, so undo stops the audio engine,
// detaches the track and starts the engine again (a short gap in the sound, as with Remove).
//
// This relies on every change to the track list either being one of these commands or clearing the
// undo history (Remove does): then the track an undo has to take out is always the last one.
class AddTrackCommand final : public Command {
public:
    using CreateFn = std::function<MixerTrack&()>;
    // Called after the track list changed: the index that was added or taken out, and which one.
    using ChangedFn = std::function<void(std::size_t index, bool added)>;

    AddTrackCommand(Mixer& mixer, AudioEngine& engine, CreateFn create, std::string label, ChangedFn changed)
        : mixer_(&mixer), engine_(&engine), create_(std::move(create)),
          label_(std::move(label)), changed_(std::move(changed)) {}

    [[nodiscard]] std::string label() const override { return label_; }

    void execute() override {
        if (parked_) {
            created_ = &mixer_->attachTrack(std::move(parked_));   // redo: the same object again
        } else {
            created_ = &create_();                                  // first time
        }
        if (changed_) changed_(mixer_->trackCount() - 1, true);
    }

    void undo() override {
        const std::size_t count = mixer_->trackCount();
        if (created_ == nullptr || count == 0 || &mixer_->trackAt(count - 1) != created_) return;   // history is stale
        engine_->stop();
        parked_ = mixer_->detachLastTrack();
        engine_->start();
        created_ = nullptr;
        if (changed_) changed_(count - 1, false);
    }

private:
    Mixer* mixer_;
    AudioEngine* engine_;
    CreateFn create_;
    std::string label_;
    ChangedFn changed_;
    MixerTrack* created_{nullptr};           // while the track is in the mixer
    std::unique_ptr<MixerTrack> parked_;     // while it is undone
};
