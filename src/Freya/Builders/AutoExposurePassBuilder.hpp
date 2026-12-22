#pragma once

#include "Freya/Core/Passes/AutoExposurePass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    class AutoExposurePassBuilder
    {
      public:
        AutoExposurePassBuilder(
            const skr::Arc<Device>&               device,
            const skr::Arc<WindowOptions>&        freyaOptions,
            const skr::Arc<EngineOptions>&        engineOptions,
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        skr::Arc<AutoExposurePass> Build();

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<WindowOptions>        mWindowOptions;
        skr::Arc<EngineOptions>        mEngineOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
