#pragma once

#include "Freya/Export.hpp"

#include "Freya/Events/EventManager.hpp"
#include "Freya/Math/Math.hpp"
#include "Freya/Platform/Display.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Platform window, event polling, and timing.
     */
    class FRA_API Window
    {
      public:
        struct Impl;

        explicit Window(std::unique_ptr<Impl> impl);
        ~Window();

        Window(const Window&)            = delete;
        Window& operator=(const Window&) = delete;

        void Update();

        /// Stable id of this window, carried by its events. Still valid after
        /// Close().
        [[nodiscard]] WindowId GetId() const;

        /// True while this window receives keyboard input.
        [[nodiscard]] bool HasKeyboardFocus() const;

        /// True while the window is minimized.
        [[nodiscard]] bool IsMinimized() const;

        [[nodiscard]] std::uint32_t GetWidth() const;
        [[nodiscard]] std::uint32_t GetHeight() const;
        [[nodiscard]] float         GetScale() const;

        /**
         * @brief Current drawable size in pixels, which differs from window
         * units on a scaled display. Asks the platform, so it is up to date
         * even before the resize event is processed. Falls back to
         * GetWidth()/GetHeight() without a native window.
         */
        [[nodiscard]] Extent2D GetPixelSize() const;

        void Resize(std::uint32_t width, std::uint32_t height);

        [[nodiscard]] bool IsRunning() const;
        void               Close();

        [[nodiscard]] float GetDeltaTime() const;

        /**
         * @brief Opaque platform window handle (SDL_Window*) without leaking
         * SDL types into the public headers. Useful for platform back-ends
         * (ImGui).
         */
        [[nodiscard]] void* NativeWindow() const;

        [[nodiscard]] bool        IsFullscreen() const;
        [[nodiscard]] WindowFlags GetWindowFlags() const;
        void                      SetFullscreen(bool enabled);
        void                      SetWindowFlags(WindowFlags flags);

        /// True when the window has no title bar or frame.
        [[nodiscard]] bool IsBorderless() const;
        /// Shows or hides the title bar and frame at runtime.
        void SetBorderless(bool borderless);

        void Minimize();
        void Maximize();
        /// Undoes Minimize or Maximize.
        void Restore();
        void Show();
        void Hide();
        /// Brings the window to the front and asks for input focus.
        void Raise();

        [[nodiscard]] bool IsMaximized() const;
        [[nodiscard]] bool IsHidden() const;

        /**
         * @brief Waits until the window system applied pending changes.
         *
         * State changes are asynchronous on some platforms: call this before
         * reading back a size or position just set. SetFullscreen,
         * SetBorderless and SetWindowFlags already do.
         */
        void Sync();

        void SetTitle(const std::string& title);

        /// Desktop position. Wayland does not report or honor positions.
        [[nodiscard]] ScreenPoint GetPosition() const;
        void                      SetPosition(ScreenPoint position);
        /// Size in window coordinates (see GetPixelSize for pixels).
        [[nodiscard]] ScreenSize    GetSize() const;
        void                        SetSize(ScreenSize size);
        void                        SetMinimumSize(ScreenSize size);
        [[nodiscard]] WindowBorders GetBordersSize() const;

        /// 0 is invisible, 1 opaque. Not supported everywhere.
        void SetOpacity(float opacity);
        /// @p rgba holds width * height pixels of 4 bytes.
        void SetIcon(std::span<const std::uint8_t> rgba, std::uint32_t width,
                     std::uint32_t height);
        void SetAlwaysOnTop(bool enabled);
        /// Keeps this window above @p parent; nullptr detaches it.
        void SetParent(const Window* parent);

        /// The display holding the window; id 0 without a native window.
        [[nodiscard]] DisplayInfo GetDisplay() const;
        /// Pixel density times content scale.
        [[nodiscard]] float GetDisplayScale() const;
        /// Pixels per window coordinate.
        [[nodiscard]] float GetPixelDensity() const;

        /**
         * @brief Lets the application define drag and resize areas of a
         * borderless window. Coordinates are window units. An empty function
         * removes it. The callback must not change the window.
         */
        void SetHitTest(
            std::function<HitTestResult(std::int32_t x, std::int32_t y)>
                hitTest);

        [[nodiscard]] bool HasMouseFocus() const;
        /// Pointer in framebuffer pixels, like MouseMoveEvent. Meaningful
        /// only while HasMouseFocus().
        [[nodiscard]] Vec2 GetMousePosition() const;
        /// Hidden, unbounded pointer; MouseMoveEvent deltas keep arriving.
        void               SetRelativeMouseMode(bool enabled);
        [[nodiscard]] bool IsRelativeMouseMode() const;
        /// Moves the pointer, in window units.
        void WarpMouse(float x, float y);

        /// Sends system shortcuts (Alt+Tab) to the window while it has focus.
        void               SetKeyboardGrab(bool grab);
        [[nodiscard]] bool IsKeyboardGrab() const;

        /// Where text is being typed, in framebuffer pixels, so the IME
        /// places its candidate list next to it.
        void SetTextInputArea(const ScreenRect& area);

        /// Mouse grab and relative mouse mode are per window. The OS applies
        /// them while the window has focus.
        [[nodiscard]] bool IsMouseGrab() const;
        void               SetMouseGrab(bool grab) const;

      private:
        friend class WindowBuilder;
        friend struct WindowNative;

        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
