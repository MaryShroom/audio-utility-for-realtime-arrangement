#pragma once

#include "ui/AuraTheme.hpp"
#include "ui/FontAtlas.hpp"
#include "ui/Layout2D.hpp"
#include "ui/QuadBatch.hpp"
#include "ui/TextDraw.hpp"

#include <SDL2/SDL.h>
#include <SDL2/SDL_opengl.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aura::ui {

struct PopupMenuItem {
    int id{-1};
    std::string label{};
    std::string shortcut{};
    bool enabled{true};
    bool checked{false};
    bool separatorAfter{false};
};

struct PopupMenuStyle {
    float itemHeight{24.0f};
    float separatorHeight{7.0f};
    float padV{4.0f};
    float padH{10.0f};
    float minWidth{160.0f};
    float maxWidth{340.0f};

    ColorRgb bg{0.14f, 0.15f, 0.18f};
    ColorRgb border{0.30f, 0.33f, 0.38f};
    ColorRgb hoverFill{0.24f, 0.27f, 0.33f};
    ColorRgb text{theme::kPaper};
    ColorRgb shortcutText{theme::kSoft};
    ColorRgb disabledText{theme::kShade};
    ColorRgb separator{0.25f, 0.27f, 0.31f};
};

struct PopupMenuFrameResult {
    bool isOpen{false};
    bool closedThisFrame{false};
    int hoveredIndex{-1};
    int clickedId{-1};
    int clickedIndex{-1};
};

class PopupMenuWindow {
public:
    PopupMenuWindow() = default;
    ~PopupMenuWindow() noexcept { close(); }

    PopupMenuWindow(const PopupMenuWindow&) = delete;
    PopupMenuWindow& operator=(const PopupMenuWindow&) = delete;

    // Opens a borderless popup near (anchorScreenX, anchorScreenY), clamped to display bounds.
    // Pass `parentWindow` when opening from a panel or UiMain so screen coords can be derived
    // easily if needed.
    bool open(
        std::vector<PopupMenuItem> items,
        int anchorScreenX,
        int anchorScreenY,
        const FontAtlas* font = nullptr,
        PopupMenuStyle style = {}
    ) {
        close();
        if (items.empty()) return false;

        style_ = style;
        items_ = std::move(items);
        font_ = font;
        hoveredIndex_ = -1;

        computeMenuSize(menuW_, menuH_);
        if (menuW_ <= 0 || menuH_ <= 0) {
            close();
            return false;
        }

        int posX = anchorScreenX;
        int posY = anchorScreenY;
        clampToDisplay(posX, posY, menuW_, menuH_);

        if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
            if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
                close();
                return false;
            }
        }

        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

        const Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS | SDL_WINDOW_SKIP_TASKBAR;
        window_ = SDL_CreateWindow("AURA_POPUP", posX, posY, menuW_, menuH_, flags);
        if (!window_) {
            close();
            return false;
        }

        glContext_ = SDL_GL_CreateContext(window_);
        if (!glContext_) {
            close();
            return false;
        }

        SDL_GL_MakeCurrent(window_, glContext_);
        SDL_GL_SetSwapInterval(1);
        refreshDrawableSize();
        return true;
    }

    // Convenience overload when you only have main-window-relative coordinates.
    bool openRelativeToWindow(
        SDL_Window* parentWindow,
        float localX,
        float localY,
        std::vector<PopupMenuItem> items,
        const FontAtlas* font = nullptr,
        PopupMenuStyle style = {}
    ) {
        int winX = 0;
        int winY = 0;
        if (parentWindow) {
            SDL_GetWindowPosition(parentWindow, &winX, &winY);
        }
        return open(
            std::move(items),
                    winX + static_cast<int>(std::lround(localX)),
                    winY + static_cast<int>(std::lround(localY)),
                    font,
                    style
        );
    }

    void close() noexcept {
        if (glContext_) {
            SDL_GL_DeleteContext(glContext_);
            glContext_ = nullptr;
        }
        if (window_) {
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }
        items_.clear();
        hoveredIndex_ = -1;
        menuW_ = 0;
        menuH_ = 0;
        drawableW_ = 0;
        drawableH_ = 0;
    }

    [[nodiscard]] bool isOpen() const noexcept { return window_ != nullptr && glContext_ != nullptr; }
    [[nodiscard]] Uint32 windowId() const noexcept { return window_ ? SDL_GetWindowID(window_) : 0; }
    [[nodiscard]] int width() const noexcept { return menuW_; }
    [[nodiscard]] int height() const noexcept { return menuH_; }

    // Handles SDL events belonging to the popup (or dismisses on Escape / focus loss /
    // outside click). Call once per frame while `isOpen()`.
    PopupMenuFrameResult handleEvent(const SDL_Event& ev) noexcept {
        PopupMenuFrameResult res{};
        res.isOpen = isOpen();
        res.hoveredIndex = hoveredIndex_;
        if (!res.isOpen) return res;

        const Uint32 myId = windowId();

        switch (ev.type) {
            case SDL_KEYDOWN:
                if (ev.key.repeat == 0 && ev.key.keysym.sym == SDLK_ESCAPE) {
                    close();
                    res.isOpen = false;
                    res.closedThisFrame = true;
                    res.hoveredIndex = -1;
                    return res;
                }
                break;

            case SDL_WINDOWEVENT:
                if (ev.window.windowID == myId) {
                    if (ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
                        ev.window.event == SDL_WINDOWEVENT_CLOSE ||
                        ev.window.event == SDL_WINDOWEVENT_HIDDEN) {
                        close();
                    res.isOpen = false;
                    res.closedThisFrame = true;
                    res.hoveredIndex = -1;
                    return res;
                    }
                    if (ev.window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
                        ev.window.event == SDL_WINDOWEVENT_RESIZED) {
                        refreshDrawableSize();
                    }
                }
                break;

            case SDL_MOUSEMOTION:
                if (ev.motion.windowID == myId) {
                    hoveredIndex_ = hitTestRow(static_cast<float>(ev.motion.x), static_cast<float>(ev.motion.y));
                    res.hoveredIndex = hoveredIndex_;
                }
                break;

            case SDL_MOUSEBUTTONDOWN:
                if (ev.button.windowID == myId) {
                    if (ev.button.button == SDL_BUTTON_LEFT) {
                        const int idx = hitTestRow(static_cast<float>(ev.button.x), static_cast<float>(ev.button.y));
                        hoveredIndex_ = idx;
                        res.hoveredIndex = idx;
                        if (idx >= 0 && idx < static_cast<int>(items_.size()) && items_[idx].enabled) {
                            res.clickedIndex = idx;
                            res.clickedId = items_[idx].id;
                            close();
                            res.isOpen = false;
                            res.closedThisFrame = true;
                            return res;
                        }
                    } else if (ev.button.button == SDL_BUTTON_RIGHT) {
                        close();
                        res.isOpen = false;
                        res.closedThisFrame = true;
                        return res;
                    }
                } else if (ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT) {
                    // Clicked in another window (such as UiMain): dismiss popup cleanly.
                    close();
                    res.isOpen = false;
                    res.closedThisFrame = true;
                    res.hoveredIndex = -1;
                    return res;
                }
                break;

            default:
                break;
        }

        return res;
    }

    // Renders the menu into this popup window's own GL context.
    void render(QuadBatch& batch, std::vector<GlyphQuadPx>& textScratch) noexcept {
        if (!isOpen()) return;

        refreshDrawableSize();
        SDL_GL_MakeCurrent(window_, glContext_);

        glViewport(0, 0, drawableW_, drawableH_);
        glClearColor(style_.bg.r, style_.bg.g, style_.bg.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        const float vw = static_cast<float>(menuW_);
        const float vh = static_cast<float>(menuH_);
        const RectPx fullClip{0.0f, 0.0f, vw, vh};

        batch.begin();
        addRectPx(batch, fullClip, menuW_, menuH_, style_.bg.r, style_.bg.g, style_.bg.b);

        float curY = style_.padV;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            const PopupMenuItem& item = items_[i];
            const RectPx rowRect{1.0f, curY, std::max(0.0f, vw - 2.0f), style_.itemHeight};

            if (static_cast<int>(i) == hoveredIndex_ && item.enabled) {
                addRectPx(
                    batch,
                    rowRect,
                    menuW_,
                    menuH_,
                    style_.hoverFill.r, style_.hoverFill.g, style_.hoverFill.b
                );
            }

            if (font_ && font_->isValid() && !item.label.empty()) {
                const ColorRgb fg = !item.enabled
                ? style_.disabledText
                : (item.checked ? theme::kLoud : style_.text);
                const float lineH = font_->ascent() - font_->descent();
                const float textTop = std::floor(rowRect.y + (rowRect.h - lineH) * 0.5f);
                const float labelX = std::floor(rowRect.x + style_.padH);

                emitTextPx(
                    batch,
                    *font_,
                    item.label.c_str(),
                    labelX,
                    textTop + font_->ascent(),
                    menuW_,
                    menuH_,
                    fg.r, fg.g, fg.b,
                    textScratch,
                    &rowRect
                );

                if (!item.shortcut.empty()) {
                    const float scW = font_->measureTextWidth(item.shortcut.c_str());
                    const float scX = std::floor(rowRect.x + rowRect.w - style_.padH - scW);
                    if (scX > labelX + 12.0f) {
                        emitTextPx(
                            batch,
                            *font_,
                            item.shortcut.c_str(),
                            scX,
                            textTop + font_->ascent(),
                            menuW_, menuH_,
                            style_.shortcutText.r, style_.shortcutText.g, style_.shortcutText.b,
                            textScratch,
                            &rowRect
                        );
                    }
                }
            }

            curY += style_.itemHeight;

            if (item.separatorAfter && i + 1 < items_.size()) {
                const float sepY = std::floor(curY + style_.separatorHeight * 0.5f);
                addRectPx(
                    batch,
                    RectPx{style_.padH, sepY, std::max(0.0f, vw - 2.0f * style_.padH), 1.0f},
                    menuW_, menuH_,
                    style_.separator.r, style_.separator.g, style_.separator.b
                );
                curY += style_.separatorHeight;
            }
        }

        emitRectOutlinePx(
            batch,
            RectPx{0.5f, 0.5f, std::max(0.0f, vw - 1.0f), std::max(0.0f, vh - 1.0f)},
            menuW_, menuH_,
            1.0f,
            style_.border.r, style_.border.g, style_.border.b
        );

        batch.flush();
        SDL_GL_SwapWindow(window_);
    }

private:
    void computeMenuSize(int& outW, int& outH) const noexcept {
        float maxRowW = style_.minWidth;
        float totalH = style_.padV * 2.0f;

        for (std::size_t i = 0; i < items_.size(); ++i) {
            const PopupMenuItem& item = items_[i];
            float rowW = style_.padH * 2.0f;
            if (font_ && font_->isValid()) {
                rowW += font_->measureTextWidth(item.label.c_str());
                if (!item.shortcut.empty()) {
                    rowW += 24.0f + font_->measureTextWidth(item.shortcut.c_str());
                }
            } else {
                rowW += static_cast<float>(item.label.size() + item.shortcut.size()) * 8.0f + 24.0f;
            }
            maxRowW = std::max(maxRowW, rowW);

            totalH += style_.itemHeight;
            if (item.separatorAfter && i + 1 < items_.size()) {
                totalH += style_.separatorHeight;
            }
        }

        outW = static_cast<int>(std::ceil(std::clamp(maxRowW, style_.minWidth, style_.maxWidth)));
        outH = static_cast<int>(std::ceil(std::max(style_.itemHeight + style_.padV * 2.0f, totalH)));
    }

    static void clampToDisplay(int& x, int& y, int w, int h) noexcept {
        SDL_Rect bounds{0, 0, 1920, 1080};
        if (SDL_GetDisplayBounds(0, &bounds) == 0) {
            const int maxX = bounds.x + bounds.w - w;
            const int maxY = bounds.y + bounds.h - h;
            x = (maxX >= bounds.x) ? std::clamp(x, bounds.x, maxX) : bounds.x;
            y = (maxY >= bounds.y) ? std::clamp(y, bounds.y, maxY) : bounds.y;
        }
    }

    int hitTestRow(float localX, float localY) const noexcept {
        if (localX < 0.0f || localX >= static_cast<float>(menuW_)) return -1;
        float curY = style_.padV;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            if (localY >= curY && localY < (curY + style_.itemHeight)) {
                return static_cast<int>(i);
            }
            curY += style_.itemHeight;
            if (items_[i].separatorAfter && i + 1 < items_.size()) {
                curY += style_.separatorHeight;
            }
        }
        return -1;
    }

    void refreshDrawableSize() noexcept {
        if (!window_) return;
        int winW = menuW_;
        int winH = menuH_;
        SDL_GetWindowSize(window_, &winW, &winH);

        int pxW = winW;
        int pxH = winH;
        if (glContext_) SDL_GL_GetDrawableSize(window_, &pxW, &pxH);

        menuW_ = std::max(1, winW);
        menuH_ = std::max(1, winH);
        drawableW_ = std::max(1, pxW);
        drawableH_ = std::max(1, pxH);
    }

    SDL_Window* window_{nullptr};
    SDL_GLContext glContext_{nullptr};
    const FontAtlas* font_{nullptr};
    PopupMenuStyle style_{};
    std::vector<PopupMenuItem> items_{};
    int hoveredIndex_{-1};
    int menuW_{0};
    int menuH_{0};
    int drawableW_{0};
    int drawableH_{0};
};

} // namespace aura::ui
