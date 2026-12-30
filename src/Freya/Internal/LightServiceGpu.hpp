#pragma once

#include "Freya/Core/LightService.hpp"
#include "Freya/Core/SpinLock.hpp"
#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"

#include <atomic>
#include <optional>
#include <vector>

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    struct LightService::Impl
    {
        void createDescriptorResources();

        skr::Arc<Device> mDevice;
        std::uint32_t    mFrameCount {};
        std::uint32_t    mMaxLights {};
        std::uint32_t    mLightCount {};
        float            mIblIntensity = 0.7f;
        float            mExposure     = 0.7f;
        LightUnits       mUnits        = LightUnits::Relative;
        float            mEv100        = 15.0f;
        /// Physical windows: automatic light range ends at this illuminance.
        float mLightCutoffLux = 0.1f;
        /// Physical windows: IBL multiplier calibrating the environment.
        float mPhysicalIblScale = 1.0f;
        float rangeOf(const Light& light) const;
        /// Metered exposure of this frame (Physical with auto exposure).
        std::optional<float> mMeteredExposure;
        float                effectiveExposure() const
        {
            if (mUnits == LightUnits::Relative)
                return mExposure;
            return mMeteredExposure.value_or(ExposureFromEv100(mEv100));
        }
        float                 mAutoExposureCompensationEv = 0.0f;
        FogSettings           mFog {};
        VolumetricFogSettings mVolumetric {};
        RenderFlags           mRenderFlags = RenderFlags::Shadows;
        /// Indexed by LightType (Point/Directional/Spot/Area).
        LightFlags mTypeFlags[4] = { LightFlags::Enabled, LightFlags::Enabled,
                                     LightFlags::Enabled, LightFlags::Enabled };

        std::vector<Light>        mLights;
        std::vector<std::uint8_t> mAlive;
        skr::Arc<Buffer>          mBuffer;    ///< LightUniformBuffer ring
        skr::Arc<Buffer>          mLightData; ///< GpuLight ring (SSBO)
        vk::DeviceSize            mLightDataStride {}; ///< bytes per frame
        std::vector<GpuLight>     mPacked;

        vk::DescriptorSetLayout        mLayout;
        vk::DescriptorPool             mPool;
        std::vector<vk::DescriptorSet> mSets;

        std::vector<LightUpload>   mStaging;
        std::atomic<std::uint32_t> mStagingCount { 0 };
        mutable SpinLock           mLock;
        bool                       mStagingOpen = false;
    };

    struct LightServiceGpu
    {
        /// Overrides the manual EV100 of a Physical window with the metered
        /// exposure, also in the header already written for @p frameIndex.
        /// Call once the frame slot's previous work has retired.
        static void SetMeteredExposure(LightService&        lights,
                                       std::uint32_t        frameIndex,
                                       std::optional<float> exposure);

        static void SetPhysicalIblScale(LightService& lights, const float scale)
        {
            lights.mImpl->mPhysicalIblScale = scale;
        }

        /// The sun of a Physical window: the first enabled directional light.
        struct Sun
        {
            Vec3 toSun       = Vec3(0.0f, 1.0f, 0.0f);
            Vec3 illuminance = Vec3(0.0f); ///< lux
        };
        static std::optional<Sun> GetSun(const LightService& lights);

        /// Keeps a LightService on Relative units in a Physical window.
        static void SetRelativeUnits(LightService& lights)
        {
            lights.mImpl->mUnits = LightUnits::Relative;
        }

        static vk::DescriptorSetLayout Layout(const LightService& lights)
        {
            return lights.mImpl->mLayout;
        }

        static vk::DescriptorSet Set(const LightService& lights,
                                     std::uint32_t       frameIndex)
        {
            return lights.mImpl->mSets[frameIndex];
        }

        /// LightUniformBuffer ring, one entry per frame.
        static skr::Arc<fra::Buffer> Buffer(const LightService& lights)
        {
            return lights.mImpl->mBuffer;
        }

        /// GpuLight storage ring; frame n starts at n * LightDataStride.
        static skr::Arc<fra::Buffer> LightData(const LightService& lights)
        {
            return lights.mImpl->mLightData;
        }

        static vk::DeviceSize LightDataStride(const LightService& lights)
        {
            return lights.mImpl->mLightDataStride;
        }

        static vk::DescriptorBufferInfo LightDataInfo(
            const LightService& lights, const std::uint32_t frameIndex)
        {
            return vk::DescriptorBufferInfo()
                .setBuffer(lights.mImpl->mLightData->Get())
                .setOffset(frameIndex * lights.mImpl->mLightDataStride)
                .setRange(lights.mImpl->mLightDataStride);
        }

        /// One past the highest LightHandle index ever handed out.
        static std::uint32_t SlotCount(const LightService& lights)
        {
            return static_cast<std::uint32_t>(lights.mImpl->mAlive.size());
        }
    };
} // namespace FREYA_NAMESPACE
