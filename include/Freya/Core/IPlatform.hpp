#pragma once

#include "Freya/Export.hpp"

#include "Freya/Platform/Display.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <span>
#include <string>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Opaque description for creating a native OS window.
     */
    struct NativeWindowDesc
    {
        std::string   title;
        std::uint32_t width       = 800;
        std::uint32_t height      = 600;
        WindowFlags   windowFlags = WindowFlags::None;
    };

    /**
     * @brief Optional observer for raw platform events (opaque native type).
     *
     * For SdlPlatform, @p nativeEvent is `const SDL_Event*`. Used by example
     * tooling (e.g. Dear ImGui) without Freya depending on ImGui.
     */
    using NativeEventObserver = void (*)(const void* nativeEvent, void* user);

    enum class SystemCursor : std::uint8_t
    {
        Arrow = 0,
        Hand,
        Move,
        NotAllowed,
        IBeam,
        HSize,
        VSize,
    };

    /**
     * @brief Platform abstraction for window lifetime and input pumping.
     *
     * One process-wide instance owns SDL (or another backend) init/shutdown,
     * creates native windows, routes polled events to Freya windows by
     * native window id, and is shared across all window scopes.
     */
    class FRA_API IPlatform
    {
      public:
        virtual ~IPlatform() = default;

        /**
         * @brief Registers a single observer invoked for every polled native
         * event (before Freya translation). Pass nullptr to clear.
         */
        virtual void SetNativeEventObserver(NativeEventObserver observer,
                                            void*               user) = 0;

        /**
         * @brief Creates a native window.
         * @param desc   Desired title / size / fullscreen
         * @param options Mutated with the actual pixel size after creation
         * @return Opaque native handle (SDL_Window* for SdlPlatform)
         */
        virtual void* CreateNativeWindow(const NativeWindowDesc& desc,
                                         WindowOptions&          options) = 0;

        /**
         * @brief Destroys a native window previously returned by
         * CreateNativeWindow. Does not shut down the platform.
         */
        virtual void DestroyNativeWindow(void* nativeWindow) = 0;

        /**
         * @brief Associates a Freya Window::Impl token with a native window
         * for event routing. @p windowToken is owned by Window.
         */
        virtual void AttachWindow(void* nativeWindow, void* windowToken) = 0;

        /**
         * @brief Removes the association created by AttachWindow.
         */
        virtual void DetachWindow(void* nativeWindow) = 0;

        /**
         * @brief Drains the platform event queue once and dispatches to the
         * owning Window by native window id. Call once per app frame.
         */
        virtual void PumpEvents() = 0;

        /**
         * @brief Blocks until an event is queued, without consuming it. The
         * default returns at once.
         */
        virtual void WaitEvents() {}

        /**
         * @brief Enable OS text input (IME) for @p nativeWindow.
         */
        virtual void StartTextInput(void* nativeWindow) = 0;

        /**
         * @brief Disable OS text input for @p nativeWindow.
         */
        virtual void StopTextInput(void* nativeWindow) = 0;

        /**
         * @brief Set the OS mouse cursor shape for the process.
         */
        virtual void SetSystemCursor(SystemCursor cursor) = 0;

        /// Where text is typed, in framebuffer pixels (IME candidates).
        virtual void SetTextInputArea(void* /*nativeWindow*/,
                                      const ScreenRect& /*area*/)
        {
        }

        virtual void SetCursorVisible(bool /*visible*/) {}

        /**
         * @brief Replaces the cursor with an image of width * height RGBA
         * pixels. SetSystemCursor has no effect until ClearCustomCursor.
         * @return false when the platform rejects the image
         */
        virtual bool SetCustomCursor(
            std::span<const std::uint8_t> /*rgba*/, std::uint32_t /*width*/,
            std::uint32_t /*height*/, std::int32_t /*hotX*/,
            std::int32_t /*hotY*/)
        {
            return false;
        }

        virtual void ClearCustomCursor() {}

        /**
         * @brief Content scale for the display that hosts @p nativeWindow.
         */
        [[nodiscard]] virtual float GetDisplayContentScale(
            void* nativeWindow) const = 0;
    };

} // namespace FREYA_NAMESPACE
