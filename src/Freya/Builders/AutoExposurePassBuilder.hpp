#pragma once

#include "Freya/Core/Passes/AutoExposurePass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/FreyaOptions.hpp"

namespace FREYA_NAMESPACE
{
    class AutoExposurePassBuilder
    {
      public:
        AutoExposurePassBuilder(
            const skr::Arc<Device>&               device,
            const skr::Arc<FreyaOptions>&         freyaOptions,
            const skr::Arc<skr::ServiceProvider>& serviceProvider);

        skr::Arc<AutoExposurePass> Build();

      private:
        skr::Arc<Device>               mDevice;
        skr::Arc<FreyaOptions>         mFreyaOptions;
        skr::Arc<skr::ServiceProvider> mServiceProvider;
    };
} // namespace FREYA_NAMESPACE
