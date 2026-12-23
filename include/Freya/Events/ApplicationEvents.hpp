#pragma once

#include "Freya/Events/EventManager.hpp"

#include <utility>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Window and input events of every window, in one place.
     *
     * A process-wide singleton: resolve it from any provider or through
     * AbstractApplication::GetApplicationEvents(). Each event is delivered to
     * the source window's scoped EventManager first, then here, as separate
     * copies. Event::windowId names the source (Window::GetId()).
     *
     * Gamepad events have no source window: they arrive here once, with
     * windowId == kNoWindowId. Events an application publishes itself, and
     * the UI events of a UiContext, are not forwarded here.
     */
    class ApplicationEvents : public EventManager
    {
      public:
        /// Like Subscribe, but only for events from window @p windowId.
        /// Release the token with Unsubscribe<T>.
        template <typename T>
            requires IsEvent<T>
        EventSubscription SubscribeWindow(const WindowId windowId,
                                          auto&&         listener)
        {
            return Subscribe<T>(
                [windowId, fn = std::forward<decltype(listener)>(listener)](
                    T& event) mutable {
                    if (event.windowId == windowId)
                        fn(event);
                });
        }
    };
} // namespace FREYA_NAMESPACE
