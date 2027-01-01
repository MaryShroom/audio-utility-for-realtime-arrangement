#pragma once

// Undo / redo history. execute() runs the command first, then merges it or pushes it.

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

class Command {
public:
    virtual ~Command() = default;

    [[nodiscard]] virtual std::string label() const { return "Edit"; }
    virtual void execute() = 0;
    virtual void undo() = 0;

    [[nodiscard]] virtual bool canMergeWith(const Command& /*other*/) const noexcept {
        return false;
    }
    virtual void mergeWith(const Command& /*other*/) {}
};

class UndoStack {
public:
    explicit UndoStack(std::size_t maxDepth = 256) noexcept;

    void setMaxDepth(std::size_t maxDepth) noexcept;
    [[nodiscard]] std::size_t maxDepth() const noexcept { return maxDepth_; }

    void execute(std::unique_ptr<Command> cmd);
    bool undo();
    bool redo();
    void clear() noexcept;

    [[nodiscard]] bool canUndo() const noexcept { return !undoStack_.empty(); }
    [[nodiscard]] bool canRedo() const noexcept { return !redoStack_.empty(); }
    [[nodiscard]] std::size_t undoCount() const noexcept { return undoStack_.size(); }
    [[nodiscard]] std::size_t redoCount() const noexcept { return redoStack_.size(); }

private:
    void trimUndoDepth() noexcept;

    std::size_t maxDepth_{256};
    std::vector<std::unique_ptr<Command>> undoStack_;
    std::vector<std::unique_ptr<Command>> redoStack_;
};
