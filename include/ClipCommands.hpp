#pragma once

#include "AudioClip.hpp"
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
