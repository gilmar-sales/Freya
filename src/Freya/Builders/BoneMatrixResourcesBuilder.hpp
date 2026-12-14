#pragma once

#include "Freya/EngineOptions.hpp"
#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    class BoneMatrixResourcesBuilder
    {
      public:
        BoneMatrixResourcesBuilder(const skr::Arc<Device>&       device,
                                   const skr::Arc<WindowOptions>& freyaOptions) :
            mDevice(device), mWindowOptions(freyaOptions)
        {
        }

        skr::Arc<BoneMatrixResources> Build()
        {
            return skr::MakeArc<BoneMatrixResources>(
                mDevice, mWindowOptions->frameCount,
                BoneMatrixResources::kDefaultCapacity);
        }

      private:
        skr::Arc<Device>       mDevice;
        skr::Arc<WindowOptions> mWindowOptions;
    };

} // namespace FREYA_NAMESPACE
