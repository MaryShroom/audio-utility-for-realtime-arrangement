#pragma once

#include "AudioClip.hpp"
#include "AudioTrack.hpp"
#include "MidiTrack.hpp"
#include "UndoStack.hpp"

#include <string>
#include <utility>
#include <vector>

class SetAudioClipCommand final : public Command {
public:
    SetAudioClipCommand(
        std::vector<AudioClip>& clips,
        std::size_t index,
        AudioClip newClip,
        std::string cmdLabel = "Edit Clip"
    )
        : clips_(clips),
          index_(index),
          before_(clips.at(index)),
          after_(std::move(newClip)),
          label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }

    void execute() override {
        if (index_ < clips_.size()) {
            clips_[index_] = after_;
        }
    }

    void undo() override {
        if (index_ < clips_.size()) {
            clips_[index_] = before_;
        }
    }

private:
    std::vector<AudioClip>& clips_;
    std::size_t index_{0};
    AudioClip before_;
    AudioClip after_;
    std::string label_;
};

// Replaces a whole track's clip list (move, trim, split, delete, duplicate). Undo puts the old
// list back. The track must outlive the command: clear the undo stack when tracks are removed.
class SetTrackClipsCommand final : public Command {
public:
    SetTrackClipsCommand(
        AudioTrack& track,
        std::vector<AudioClip> before,
        std::vector<AudioClip> after,
        std::string cmdLabel
    )
        : track_(&track),
          before_(std::move(before)),
          after_(std::move(after)),
          label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { track_->setClips(after_); }
    void undo() override { track_->setClips(before_); }

private:
    AudioTrack* track_;
    std::vector<AudioClip> before_;
    std::vector<AudioClip> after_;
    std::string label_;
};

// Several tracks changed by one edit (a clip moved from one track to another). Undo restores all.
class SetTracksClipsCommand final : public Command {
public:
    struct Entry {
        AudioTrack* track;
        std::vector<AudioClip> before;
        std::vector<AudioClip> after;
    };

    SetTracksClipsCommand(std::vector<Entry> entries, std::string cmdLabel)
        : entries_(std::move(entries)), label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { for (Entry& e : entries_) e.track->setClips(e.after); }
    void undo() override { for (Entry& e : entries_) e.track->setClips(e.before); }

private:
    std::vector<Entry> entries_;
    std::string label_;
};

// Replaces a MIDI track's clip list (move, trim, split, delete, duplicate). Undo puts the old list
// back. The track must outlive the command: clear the undo stack when tracks are removed.
class SetMidiInstancesCommand final : public Command {
public:
    SetMidiInstancesCommand(
        MidiTrack& track,
        std::vector<MidiClipInstance> before,
        std::vector<MidiClipInstance> after,
        std::string cmdLabel
    )
        : track_(&track),
          before_(std::move(before)),
          after_(std::move(after)),
          label_(std::move(cmdLabel)) {}

    [[nodiscard]] std::string label() const override { return label_; }
    void execute() override { track_->setInstances(after_); }
    void undo() override { track_->setInstances(before_); }

private:
    MidiTrack* track_;
    std::vector<MidiClipInstance> before_;
    std::vector<MidiClipInstance> after_;
    std::string label_;
};
