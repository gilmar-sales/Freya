#pragma once

#include "Freya/Core/IPlatform.hpp"
#include "Freya/Core/Window.hpp"
#include "Freya/Events/ApplicationEvents.hpp"

#include <SDL3/SDL.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace FREYA_NAMESPACE
{
    struct Window::Impl
    {
        skr::Arc<EventManager>        eventManager;
        skr::Arc<ApplicationEvents>   applicationEvents;
        WindowId                      id = kNoWindowId;
        skr::Arc<WindowOptions>       freyaOptions;
        skr::Arc<IPlatform>           platform;
        skr::Arc<skr::Logger<Window>> logger;

        std::vector<SDL_Gamepad*> gamepads;
        SDL_Window*               window    = nullptr;
        bool                      running   = true;
        float                     deltaTime = 0;

        unsigned frames            = 0;
        Uint64   previousCounter   = 0;
        double   secondTime        = 0;
        bool     timingInitialized = false;

        std::function<HitTestResult(std::int32_t, std::int32_t)> hitTest;

        /// @p forwardGlobal is false for the extra copies of an event that is
        /// fanned out to every window.
        static void DispatchEvent(Impl* impl, const SDL_Event& sdlEvent,
                                  bool forwardGlobal = true);
        void        handleEvent(const SDL_Event& sdlEvent, bool forwardGlobal);
        /// Leaves the loop and destroys the native window.
        void close();

        /// Sends to this window's subscribers, then to the global ones.
        template <typename T>
        void publish(T event, const WindowId source, const bool forwardGlobal)
        {
            event.windowId = source;
            eventManager->Send(event);
            if (forwardGlobal && applicationEvents)
                applicationEvents->Send(std::move(event));
        }
    };

    struct WindowNative
    {
        static SDL_Window* Get(const Window& window);
    };
} // namespace FREYA_NAMESPACE
