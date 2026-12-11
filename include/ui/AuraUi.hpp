#pragma once

#include "AudioEngine.hpp"
#include "Mixer.hpp"
#include "Transport.hpp"

namespace aura::ui {

// Opens the window and runs until you close it. Returns false if it could not open.
bool runUi(AudioEngine& engine, Transport& transport, Mixer& mixer);

// Colours and spacing. Called once.
void setupStyle();

// Draws one frame. dt = seconds since the last frame.
void drawAura(AudioEngine& engine, Transport& transport, Mixer& mixer, float dt);

} // namespace aura::ui
