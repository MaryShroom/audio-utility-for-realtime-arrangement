#include "UndoStack.hpp"

#include <algorithm>
#include <utility>

UndoStack::UndoStack(std::size_t maxDepth) noexcept
    : maxDepth_(maxDepth) {}

void UndoStack::setMaxDepth(std::size_t maxDepth) noexcept {
    maxDepth_ = maxDepth;
    trimUndoDepth();
}

void UndoStack::trimUndoDepth() noexcept {
    if (maxDepth_ == 0) {
        undoStack_.clear();
        redoStack_.clear();
        return;
    }
    if (undoStack_.size() > maxDepth_) {
        const std::size_t excess = undoStack_.size() - maxDepth_;
        undoStack_.erase(undoStack_.begin(), undoStack_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
    if (redoStack_.size() > maxDepth_) {
        const std::size_t excess = redoStack_.size() - maxDepth_;
        redoStack_.erase(redoStack_.begin(), redoStack_.begin() + static_cast<std::ptrdiff_t>(excess));
    }
}

void UndoStack::execute(std::unique_ptr<Command> cmd) {
    if (!cmd) return;

    cmd->execute();

    if (maxDepth_ == 0) {
        undoStack_.clear();
        redoStack_.clear();
        return;
    }

    if (!undoStack_.empty() && redoStack_.empty() && undoStack_.back()->canMergeWith(*cmd)) {
        undoStack_.back()->mergeWith(*cmd);
        return;
    }

    undoStack_.push_back(std::move(cmd));
    redoStack_.clear();
    trimUndoDepth();
}

bool UndoStack::undo() {
    if (undoStack_.empty()) return false;

    std::unique_ptr<Command> cmd = std::move(undoStack_.back());
    undoStack_.pop_back();
    cmd->undo();
    redoStack_.push_back(std::move(cmd));
    trimUndoDepth();
    return true;
}

bool UndoStack::redo() {
    if (redoStack_.empty()) return false;

    std::unique_ptr<Command> cmd = std::move(redoStack_.back());
    redoStack_.pop_back();
    cmd->execute();
    undoStack_.push_back(std::move(cmd));
    return true;
}

void UndoStack::clear() noexcept {
    undoStack_.clear();
    redoStack_.clear();
}
