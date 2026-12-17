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

struct PopupMenuWindowItem {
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

    // Opens a borderless popup near (anchorScreenX, anchorScreenY), clamped to the display that
    // holds the main window. Call it from the UI thread with the main window's GL context current
    // (the normal state inside the UI loop): the popup gets its own context that SHARES with it, so
    // `font`'s texture can be used here, and the main context is made current again before
    // returning. `font` must outlive the popup.
    bool open(
        std::vector<PopupMenuWindowItem> items,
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

        if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
            if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
                close();
                return false;
            }
        }

        // Whatever is current now is the main window: remember it, so it is current again after
        // every call that makes the popup's context current.
        parentWindow_ = SDL_GL_GetCurrentWindow();
        parentContext_ = SDL_GL_GetCurrentContext();

        int posX = anchorScreenX;
        int posY = anchorScreenY;
        clampToDisplay(parentWindow_, posX, posY, menuW_, menuH_);

        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

        // A popup menu is not a normal window: no taskbar entry, above the main window. On X11
        // SDL_WINDOW_POPUP_MENU makes the window manager leave it alone, so it never takes the
        // keyboard focus: handleEvent() therefore also reacts to Escape from the main window, and
        // update() watches the mouse buttons itself to close the popup on a click outside it.
        Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_BORDERLESS | SDL_WINDOW_SKIP_TASKBAR |
                       SDL_WINDOW_ALWAYS_ON_TOP;
#ifdef SDL_WINDOW_POPUP_MENU
        flags |= SDL_WINDOW_POPUP_MENU;
#endif
        window_ = SDL_CreateWindow("AURA_POPUP", posX, posY, menuW_, menuH_, flags);
        if (!window_) {
            close();
            return false;
        }

        // Share textures and buffers with the main context (vertex arrays are never shared, so the
        // popup draws with its own QuadBatch). Only the popup's context gets the flag.
        if (parentContext_ != nullptr) SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
        glContext_ = SDL_GL_CreateContext(window_);
        SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
        if (!glContext_) {
            close();
            return false;
        }

        SDL_GL_MakeCurrent(window_, glContext_);
        SDL_GL_SetSwapInterval(0);   // the main window's vsync paces the frame; a second wait here would halve it
        refreshDrawableSize();
        restoreParentContext();

        SDL_ShowWindow(window_);
        SDL_RaiseWindow(window_);
        // Buttons that are already down (the click that opened this menu, or picked the item that
        // opened the next list) must not count as a click outside.
        buttonsPrev_ = SDL_GetGlobalMouseState(nullptr, nullptr);
        SDL_CaptureMouse(SDL_TRUE);   // best effort: clicks outside the popup still reach update()/handleEvent()
        return true;
    }

    // Convenience overload when you only have main-window-relative coordinates.
    bool openRelativeToWindow(
        SDL_Window* parentWindow,
        float localX,
        float localY,
        std::vector<PopupMenuWindowItem> items,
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
        if (window_ && glContext_) {
            SDL_GL_MakeCurrent(window_, glContext_);   // its GL objects are freed in its own context
            batch_.shutdown();
        }
        if (glContext_) {
            SDL_GL_DeleteContext(glContext_);
            glContext_ = nullptr;
        }
        if (window_) {
            SDL_CaptureMouse(SDL_FALSE);
            SDL_DestroyWindow(window_);
            window_ = nullptr;
        }
        restoreParentContext();
        parentWindow_ = nullptr;
        parentContext_ = nullptr;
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
    // outside click). Call it for EVERY event while `isOpen()`, whichever window it is for: the
    // popup may never get the keyboard focus, so Escape arrives through the main window, and the
    // caller should not use that Escape for anything else while the popup is open.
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
                    if (ev.button.x < 0 || ev.button.y < 0 || ev.button.x >= menuW_ || ev.button.y >= menuH_) {
                        // Mouse capture reports a click outside the popup through the popup window.
                        close();
                        res.isOpen = false;
                        res.closedThisFrame = true;
                        res.hoveredIndex = -1;
                        return res;
                    }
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

    // Call once per frame while open. Closes the popup when a mouse button is down outside it:
    // a click in another application never reaches this program as an event, but the global mouse
    // state is still readable (X11 / XWayland).
    PopupMenuFrameResult update() noexcept {
        PopupMenuFrameResult res{};
        res.isOpen = isOpen();
        res.hoveredIndex = hoveredIndex_;
        if (!res.isOpen) return res;

        int gx = 0;
        int gy = 0;
        const Uint32 buttons = SDL_GetGlobalMouseState(&gx, &gy);
        const Uint32 newlyDown = buttons & ~buttonsPrev_;   // pressed since the last call
        buttonsPrev_ = buttons;
        if ((newlyDown & (SDL_BUTTON_LMASK | SDL_BUTTON_RMASK)) != 0) {
            int wx = 0;
            int wy = 0;
            SDL_GetWindowPosition(window_, &wx, &wy);
            if (gx < wx || gy < wy || gx >= wx + menuW_ || gy >= wy + menuH_) {
                close();
                res.isOpen = false;
                res.closedThisFrame = true;
                res.hoveredIndex = -1;
            }
        }
        return res;
    }

    // Renders the menu into this popup window's own GL context, then makes the main window's
    // context current again.
    void render() noexcept {
        if (!isOpen()) return;

        SDL_GL_MakeCurrent(window_, glContext_);
        refreshDrawableSize();
        QuadBatch& batch = batch_;
        std::vector<GlyphQuadPx>& textScratch = textScratch_;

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
            const PopupMenuWindowItem& item = items_[i];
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
        restoreParentContext();
    }

private:
    void computeMenuSize(int& outW, int& outH) const noexcept {
        float maxRowW = style_.minWidth;
        float totalH = style_.padV * 2.0f;

        for (std::size_t i = 0; i < items_.size(); ++i) {
            const PopupMenuWindowItem& item = items_[i];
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

    static void clampToDisplay(SDL_Window* parent, int& x, int& y, int w, int h) noexcept {
        SDL_Rect bounds{0, 0, 1920, 1080};
        int display = parent ? SDL_GetWindowDisplayIndex(parent) : 0;
        if (display < 0) display = 0;
        if (SDL_GetDisplayBounds(display, &bounds) == 0) {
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

    void restoreParentContext() noexcept {
        if (parentWindow_ && parentContext_) SDL_GL_MakeCurrent(parentWindow_, parentContext_);
    }

    SDL_Window* window_{nullptr};
    SDL_GLContext glContext_{nullptr};
    SDL_Window* parentWindow_{nullptr};      // the main window and its context, made current again after the popup draws
    Uint32 buttonsPrev_{0};   // SDL_GetGlobalMouseState() buttons at the last open()/update()
    SDL_GLContext parentContext_{nullptr};
    QuadBatch batch_{};                      // the popup's own: its GL objects live in the popup's context
    std::vector<GlyphQuadPx> textScratch_{};
    const FontAtlas* font_{nullptr};
    PopupMenuStyle style_{};
    std::vector<PopupMenuWindowItem> items_{};
    int hoveredIndex_{-1};
    int menuW_{0};
    int menuH_{0};
    int drawableW_{0};
    int drawableH_{0};
};

} // namespace aura::ui
