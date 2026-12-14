#pragma once

#include "Freya/EngineOptions.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Instance.hpp"
#include "Freya/Core/Vulkan/PhysicalDevice.hpp"
#include "Freya/Core/Vulkan/Surface.hpp"
#include "Freya/Core/Window.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    class Instance;
    class PhysicalDevice;
    class Window;
    struct WindowOptions;

    /**
     * @brief Builder for creating Surface objects from SDL3 window.
     *
     * @param instance      Instance reference
     * @param physicalDevice Physical device reference
     * @param window         Window reference
     * @param freyaOptions   Freya options reference
     * @param logger         Logger reference
     */
    class SurfaceBuilder
    {
      public:
        SurfaceBuilder(const skr::Arc<Instance>&       instance,
                       const skr::Arc<PhysicalDevice>& physicalDevice,
                       const skr::Arc<Window>&         window,
                       const skr::Arc<WindowOptions>&   freyaOptions,
                       const skr::Arc<skr::Logger<SurfaceBuilder>>& logger) :
            mInstance(instance), mPhysicalDevice(physicalDevice),
            mWindow(window), mWindowOptions(freyaOptions), mLogger(logger)
        {
        }

        /**
         * @brief Builds and returns the Surface object.
         * @return Shared pointer to created Surface
         */
        skr::Arc<Surface> Build();

      private:
        skr::Arc<skr::Logger<SurfaceBuilder>> mLogger;   ///< Logger reference
        skr::Arc<Window>                      mWindow;   ///< Window reference
        skr::Arc<Instance>                    mInstance; ///< Instance reference
        skr::Arc<PhysicalDevice> mPhysicalDevice; ///< Physical device reference
        skr::Arc<WindowOptions>   mWindowOptions;   ///< Freya options reference
    };

} // namespace FREYA_NAMESPACE
