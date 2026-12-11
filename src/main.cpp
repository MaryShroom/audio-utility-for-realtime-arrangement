#include "AudioEngine.hpp"

#if defined(AURA_HAS_UI)
#include "ui/UiRenderer.hpp"
#include "ui/UiSnapshot.hpp"
#include "ui/UiWindow.hpp"

#include <SDL2/SDL.h>
#endif

#include <cstdint>
#include <iostream>

int main() {
    AudioConfig cfg{};
    AudioEngine engine(cfg, 512);
    engine.start();

#if defined(AURA_HAS_UI)
    aura::ui::SnapshotBridge bridge;
    aura::ui::UiWindow window(aura::ui::UiConfig{
        .title = "AURA",
        .width = 800,
        .height = 600,
        .targetFps = 30,
        .vsync = true,
    });
    aura::ui::UiRenderer renderer;

    if (!window.isValid()) {
        std::cerr << "Failed to initialize UI window\n";
        engine.stop();
        return 1;
    }

    while (window.isValid() && window.pollEvents(33)) {
        const std::uint64_t frameStartMs = SDL_GetTicks64();

        bridge.publish(engine.buildUiSnapshot());
        const aura::ui::UiSnapshot snapshot = bridge.read();

        renderer.render(window, snapshot);
        window.endFrame();
        window.paceFrame(frameStartMs);
    }
#else
    // Non-UI mode: keep engine running until stopped/signaled
    while (engine.isRunning()) {
        SDL_Delay(50); // or std::this_thread::sleep_for(...)
    }
#endif

    engine.stop();
    return 0;
}
