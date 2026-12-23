#pragma once

#include "Freya/Export.hpp"

#include "Freya/Events/EventManager.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <memory>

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
