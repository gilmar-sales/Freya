#pragma once

#include "Freya/Asset/BoneMatrixResources.hpp"
#include "Freya/Core/Gpu/GpuAnimCache.hpp"
#include "Freya/Core/Gpu/GpuAnimPass.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/EngineOptions.hpp"
#include "Freya/WindowOptions.hpp"

namespace FREYA_NAMESPACE
{
    class GpuAnimPassBuilder
    {
      public:
        GpuAnimPassBuilder(
            const skr::Arc<Device>&                          device,
            const skr::Arc<WindowOptions>&                   freyaOptions,
            const skr::Arc<EngineOptions>&                   engineOptions,
            const skr::Arc<BoneMatrixResources>&             boneResources,
            const skr::Arc<skr::ServiceProvider>&            serviceProvider,
            const skr::Arc<GpuAnimCacheRegistry>&            cacheRegistry,
            const skr::Arc<skr::Logger<GpuAnimPassBuilder>>& logger) :
            mDevice(device), mWindowOptions(freyaOptions),
            mEngineOptions(engineOptions), mBoneResources(boneResources),
            mServiceProvider(serviceProvider), mCacheRegistry(cacheRegistry),
            mLogger(logger)
        {
        }

        skr::Arc<GpuAnimPass> Build();

      private:
        skr::Arc<Device>                          mDevice;
        skr::Arc<WindowOptions>                   mWindowOptions;
        skr::Arc<EngineOptions>                   mEngineOptions;
        skr::Arc<BoneMatrixResources>             mBoneResources;
        skr::Arc<skr::ServiceProvider>            mServiceProvider;
        skr::Arc<GpuAnimCacheRegistry>            mCacheRegistry;
        skr::Arc<skr::Logger<GpuAnimPassBuilder>> mLogger;
    };

} // namespace FREYA_NAMESPACE
