#pragma once

#include "ui/UiSnapshot.hpp"

namespace aura::ui {

class QuadBatch;

class TransportIndicator {
public:
    void render(QuadBatch& batch, const UiSnapshot& snapshot, int width, int height) const noexcept;
};

} // namespace aura::ui
