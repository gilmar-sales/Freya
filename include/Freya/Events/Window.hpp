#pragma once

#include "Freya/Events/Event.hpp"

#include <cstdint>
#include <string>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Event fired when window requests close.
     */
    struct WindowCloseEvent : Event
    {
    };

    /**
     * @brief The user asked to close the window (title bar button, Alt+F4).
     *
     * The window is destroyed after every subscriber ran, unless one of them
     * called Cancel(). Window::Close() does not send this event. Cancel()
     * works only while the event is being delivered.
     */
    struct WindowCloseRequestedEvent : Event
    {
        bool* cancel = nullptr;

        /// Keeps the window open, for instance to ask about unsaved changes.
        void Cancel() const
        {
            if (cancel)
                *cancel = true;
        }
    };

    /**
     * @brief Event fired when window is resized.
     *
     * @param width  New window width
     * @param height New window height
     */
    struct WindowResizeEvent : Event
    {
        std::int32_t width;  ///< New window width
        std::int32_t height; ///< New window height
    };

    struct WindowFocusGainedEvent : Event
    {
    };

    struct WindowFocusLostEvent : Event
    {
    };

    struct WindowMinimizedEvent : Event
    {
    };

    struct WindowMaximizedEvent : Event
    {
    };

    struct WindowRestoredEvent : Event
    {
    };

    /// The window is completely covered; drawing it has no visible effect.
    struct WindowOccludedEvent : Event
    {
    };

    struct WindowMovedEvent : Event
    {
        std::int32_t x = 0;
        std::int32_t y = 0;
    };

    /**
     * @brief The content or display scale of the window changed.
     *
     * Some platforms send it late while a window is dragged between displays:
     * follow it with WindowDisplayChangedEvent and resize events, or poll
     * Window::GetScale.
     */
    struct WindowDisplayScaleChangedEvent : Event
    {
        float scale = 1.0f; ///< Window::GetScale() at delivery
    };

    /// The window moved to another display.
    struct WindowDisplayChangedEvent : Event
    {
        std::uint32_t display = 0; ///< DisplayInfo::id
    };

    /// Starts a group of DropFileEvent / DropTextEvent.
    struct DropBeginEvent : Event
    {
    };

    /// A file or folder dropped on the window.
    struct DropFileEvent : Event
    {
        std::string path;    ///< UTF-8
        float       x = 0.f; ///< Framebuffer pixels
        float       y = 0.f;
    };

    /// Text dropped on the window.
    struct DropTextEvent : Event
    {
        std::string text;    ///< UTF-8
        float       x = 0.f; ///< Framebuffer pixels
        float       y = 0.f;
    };

    /// Ends a group of drop events.
    struct DropCompleteEvent : Event
    {
    };
}; // namespace FREYA_NAMESPACE
