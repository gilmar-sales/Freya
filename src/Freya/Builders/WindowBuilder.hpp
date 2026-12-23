#pragma once

#include "Freya/Core/IPlatform.hpp"
#include "Freya/Core/Window.hpp"
#include "Freya/Events/ApplicationEvents.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    /**
     * @brief Builder for creating Window objects.
     *
     * Creates the native window through IPlatform and wires EventManager /
     * WindowOptions into Window::Impl.
     */
    class WindowBuilder
    {
      public:
        WindowBuilder(const skr::Arc<EventManager>&               eventManager,
                      const skr::Arc<WindowOptions>&              freyaOptions,
                      const skr::Arc<IPlatform>&                  platform,
                      const skr::Arc<skr::Logger<WindowBuilder>>& logger,
                      const skr::Arc<skr::Logger<Window>>&        windowLogger,
                      const skr::Arc<ApplicationEvents>& applicationEvents) :
            mEventManager(eventManager), mWindowOptions(freyaOptions),
            mPlatform(platform), mLogger(logger), mWindowLogger(windowLogger),
            mApplicationEvents(applicationEvents)
        {
        }

        /**
         * @brief Builds and returns the Window object.
         * @return Shared pointer to created Window
         */
        skr::Arc<Window> Build();

      private:
        skr::Arc<EventManager>               mEventManager;
        skr::Arc<WindowOptions>              mWindowOptions;
        skr::Arc<IPlatform>                  mPlatform;
        skr::Arc<skr::Logger<WindowBuilder>> mLogger;
        skr::Arc<skr::Logger<Window>>        mWindowLogger;
        skr::Arc<ApplicationEvents>          mApplicationEvents;
    };

} // namespace FREYA_NAMESPACE
