#include "Freya/Core/Lighting/VolumetricMath.hpp"
#include "Freya/Core/Limits.hpp"
#include "Freya/Core/Vulkan/UniformBuffer.hpp"
#include "Freya/Internal/LightServiceGpu.hpp"
#include "Freya/WindowOptions.hpp"

#include "Freya/Builders/BufferBuilder.hpp"

#include "Freya/Math/Math.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
namespace FREYA_NAMESPACE
{
    float EffectiveLightRange(const Light& light)
    {
        if (light.type == LightType::Directional ||
            light.type == LightType::Area)
            return 0.0f;
        if (light.range > 0.0f)
            return light.range;
        // radius / (d^2 + 1) * peak = cutoff  ->  d
        constexpr float kAutoRangeCutoff = 0.01f;
        const float     peak =
            std::max({ light.color.x, light.color.y, light.color.z }) *
            light.intensity * light.radius;
        const float d2 = peak / kAutoRangeCutoff - 1.0f;
        return d2 > 0.0f ? std::sqrt(d2) : 1e-3f;
    }

    float LightService::Impl::rangeOf(const Light& light) const
    {
        if (mUnits == LightUnits::Relative || light.range > 0.0f ||
            light.type == LightType::Directional ||
            light.type == LightType::Area)
            return EffectiveLightRange(light);
        // candela / d^2 = cutoff lux  ->  d. Independent of the exposure, so
        // culling does not change with the camera.
        const float candela =
            std::max({ light.color.x, light.color.y, light.color.z }) *
            light.intensity;
        return std::max(std::sqrt(candela / std::max(mLightCutoffLux, 1e-6f)),
                        1e-3f);
    }

    float LightService::GetLightRange(const Light& light) const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->rangeOf(light);
    }

    LightService::LightService(
        const skr::Arc<skr::ServiceProvider>& serviceProvider) :
        mImpl(std::make_unique<Impl>())
    {
        const auto device  = serviceProvider->GetService<Device>();
        const auto options = serviceProvider->GetService<WindowOptions>();

        mImpl->mDevice         = device;
        mImpl->mFrameCount     = options->frameCount;
        mImpl->mMaxLights      = std::min(options->maxLights, kMaxLights);
        mImpl->mLightCount     = 0;
        mImpl->mLayout         = nullptr;
        mImpl->mPool           = nullptr;
        mImpl->mIblIntensity   = options->iblIntensity;
        mImpl->mExposure       = options->exposure;
        mImpl->mUnits          = options->lightUnits;
        mImpl->mEv100          = options->ev100;
        mImpl->mLightCutoffLux = options->lightCutoffLux;
        mImpl->mAutoExposureCompensationEv =
            options->autoExposureCompensationEv;
        mImpl->mFog        = options->fog;
        mImpl->mVolumetric = options->volumetricFog;

        const auto bufferSize =
            sizeof(LightUniformBuffer) * options->frameCount;

        mImpl->mBuffer = BufferBuilder(mImpl->mDevice)
                             .SetUsage(BufferUsage::Uniform)
                             .SetSize(bufferSize)
                             .Build();

        // Storage offsets must honour minStorageBufferOffsetAlignment
        // (<= 256 on every conformant device).
        const vk::DeviceSize lightBytes =
            std::max<vk::DeviceSize>(1u, mImpl->mMaxLights) * sizeof(GpuLight);
        mImpl->mLightDataStride =
            (lightBytes + 255u) & ~vk::DeviceSize { 255u };
        mImpl->mLightData =
            BufferBuilder(mImpl->mDevice)
                .SetUsage(BufferUsage::Storage)
                .SetSize(mImpl->mLightDataStride * options->frameCount)
                .Build();
        mImpl->mPacked.reserve(mImpl->mMaxLights);

        mImpl->createDescriptorResources();
    }

    LightService::~LightService()
    {
        if (!mImpl || !mImpl->mDevice)
            return;

        mImpl->mDevice->WaitIdle();

        auto& vkDevice = mImpl->mDevice->Get();

        if (mImpl->mPool)
        {
            vkDevice.destroyDescriptorPool(mImpl->mPool);
        }

        if (mImpl->mLayout)
        {
            vkDevice.destroyDescriptorSetLayout(mImpl->mLayout);
        }
    }

    LightService::LightService(LightService&& other) noexcept = default;
    LightService& LightService::operator=(LightService&& other) noexcept =
        default;

    namespace
    {

        bool IsGlobal(const LightType type)
        {
            return type == LightType::Directional || type == LightType::Area;
        }

        /// Packs the live, enabled lights: directional / area first (they
        /// reach every pixel), then point / spot (tile-culled). Returns the
        /// global count.
        std::uint32_t PackLights(
            const std::vector<Light>&        lights,
            const std::vector<std::uint8_t>& alive,
            const std::uint32_t maxPacked, const RenderFlags renderFlags,
            const LightFlags typeFlags[4], std::vector<GpuLight>& out,
            const LightService::Impl& impl)
        {
            const bool shadowsEnabled =
                HasFlag(renderFlags, RenderFlags::Shadows);
            out.clear();
            std::uint32_t globals = 0;

            const auto pack = [&](const bool globalPass) {
                for (std::uint32_t n = 0;
                     n < lights.size() && out.size() < maxPacked; ++n)
                {
                    if (n >= alive.size() || !alive[n])
                        continue;
                    const auto& light = lights[n];
                    if (IsGlobal(light.type) != globalPass)
                        continue;
                    const auto typeIndex =
                        static_cast<std::uint32_t>(light.type);
                    const bool on =
                        typeIndex < 4u &&
                        HasFlag(typeFlags[typeIndex], LightFlags::Enabled) &&
                        HasFlag(light.flags, LightFlags::Enabled) &&
                        light.intensity > 0.0f;
                    if (!on)
                        continue;

                    const float range = globalPass ? 0.0f : impl.rangeOf(light);
                    // A negative radius selects inverse-square falloff.
                    const float radius = impl.mUnits == LightUnits::Physical
                                             ? -1.0f
                                             : light.radius;
                    const bool  castShadows =
                        shadowsEnabled &&
                        HasFlag(light.flags, LightFlags::CastShadows);
                    out.push_back(GpuLight {
                        .positionType = Vec4(light.position,
                                             static_cast<float>(light.type)),
                        .colorRadius  = Vec4(light.color, radius),
                        .directionInner =
                            Vec4(light.direction, light.innerCutoff),
                        .outerIntensity =
                            Vec4(light.outerCutoff, light.intensity,
                                 light.halfHeight, castShadows ? 1.0f : 0.0f),
                        .tangentRange = Vec4(light.tangent, range),
                        .idPad = Vec4(static_cast<float>(n), 0.f, 0.f, 0.f),
                    });
                    if (globalPass)
                        ++globals;
                }
            };
            pack(true);
            pack(false);
            return globals;
        }
    } // namespace

    void LightService::applyLightUpdate(const LightHandle handle,
                                        const Light&      light)
    {
        auto&               i     = *mImpl;
        const std::uint32_t index = handle.Index();
        if (index >= i.mAlive.size() || !i.mAlive[index])
            return;
        i.mLights[index] = light;
    }

    void LightService::enqueueOrApplyUpdate(const LightHandle handle,
                                            const Light&      light)
    {
        auto& i = *mImpl;
        if (i.mStagingOpen)
        {
            const LightUpload upload { handle, light };
            UploadLightUploads(std::span<const LightUpload>(&upload, 1));
            return;
        }
        SpinLockGuard lock(i.mLock);
        applyLightUpdate(handle, light);
    }

    void LightService::mutateLight(const LightHandle                  handle,
                                   const std::function<void(Light&)>& mutate)
    {
        if (!handle)
            return;
        auto& i = *mImpl;
        if (i.mStagingOpen)
        {
            Light light {};
            {
                SpinLockGuard       lock(i.mLock);
                const std::uint32_t index = handle.Index();
                if (index >= i.mAlive.size() || !i.mAlive[index])
                    return;
                light = i.mLights[index];
                mutate(light);
            }
            enqueueOrApplyUpdate(handle, light);
            return;
        }

        SpinLockGuard       lock(i.mLock);
        const std::uint32_t index = handle.Index();
        if (index >= i.mAlive.size() || !i.mAlive[index])
            return;
        mutate(i.mLights[index]);
    }

    LightHandle LightService::AddLight(const Light& light)
    {
        SpinLockGuard lock(mImpl->mLock);
        auto&         i = *mImpl;
        if (i.mLightCount >= i.mMaxLights)
        {
            return {};
        }

        for (std::uint32_t n = 0; n < i.mAlive.size(); ++n)
        {
            if (!i.mAlive[n])
            {
                i.mLights[n] = light;
                i.mAlive[n]  = 1;
                ++i.mLightCount;
                return LightHandle { n };
            }
        }

        i.mLights.push_back(light);
        i.mAlive.push_back(1);
        ++i.mLightCount;
        return LightHandle { static_cast<std::uint32_t>(i.mLights.size() - 1) };
    }

    void LightService::RemoveLight(const LightHandle handle)
    {
        if (!handle)
            return;
        SpinLockGuard       lock(mImpl->mLock);
        auto&               i     = *mImpl;
        const std::uint32_t index = handle.Index();
        if (index >= i.mAlive.size() || !i.mAlive[index])
            return;

        i.mAlive[index] = 0;
        --i.mLightCount;
    }

    void LightService::UpdateLightPosition(const LightHandle handle,
                                           const Vec3&       position)
    {
        mutateLight(handle, [&](Light& light) { light.position = position; });
    }

    void LightService::SetLightColor(const LightHandle handle,
                                     const Vec3&       color)
    {
        mutateLight(handle, [&](Light& light) { light.color = color; });
    }

    void LightService::SetLightIntensity(const LightHandle handle,
                                         const float       intensity)
    {
        mutateLight(handle, [&](Light& light) { light.intensity = intensity; });
    }

    void LightService::SetLightDirection(const LightHandle handle,
                                         const Vec3&       direction)
    {
        mutateLight(handle, [&](Light& light) {
            const auto len2 = Dot(direction, direction);
            if (len2 > 1e-12f)
                light.direction = direction * (1.0f / std::sqrt(len2));
        });
    }

    void LightService::SetLightRadius(const LightHandle handle,
                                      const float       radius)
    {
        mutateLight(handle, [&](Light& light) { light.radius = radius; });
    }

    void LightService::UpdateLight(const LightHandle handle, const Light& light)
    {
        if (!handle)
            return;
        enqueueOrApplyUpdate(handle, light);
    }

    const Light* LightService::GetLight(const LightHandle handle) const
    {
        if (!handle)
            return nullptr;
        // Pointer into the live vector: copy immediately. Invalidated by
        // AddLight (realloc) or Remove/Clear. Must not be held across those
        // calls nor used from another thread without external sync.
        auto&               i     = *mImpl;
        const std::uint32_t index = handle.Index();
        SpinLockGuard       lock(i.mLock);
        if (index >= i.mAlive.size() || !i.mAlive[index])
            return nullptr;
        return &i.mLights[index];
    }

    void LightService::ClearLights()
    {
        SpinLockGuard lock(mImpl->mLock);
        auto&         i = *mImpl;
        i.mLights.clear();
        i.mAlive.clear();
        i.mLightCount = 0;
    }

    void LightService::BeginLightUploads()
    {
        auto& i        = *mImpl;
        i.mStagingOpen = true;
        i.mStagingCount.store(0, std::memory_order_relaxed);
    }

    void LightService::ReserveLightUploads(const std::uint32_t count)
    {
        SpinLockGuard lock(mImpl->mLock);
        if (mImpl->mStaging.size() < count)
            mImpl->mStaging.resize(count);
    }

    void LightService::UploadLightUploads(
        const std::span<const LightUpload> uploads)
    {
        const auto n = static_cast<std::uint32_t>(uploads.size());
        if (n == 0)
            return;

        auto&      i = *mImpl;
        const auto base =
            i.mStagingCount.fetch_add(n, std::memory_order_relaxed);

        SpinLockGuard lock(i.mLock);
        if (base + n > i.mStaging.size())
        {
            const auto grown = std::max(
                base + n,
                std::max<std::uint32_t>(
                    1u, static_cast<std::uint32_t>(i.mStaging.size()) * 2u));
            i.mStaging.resize(grown);
        }
        std::copy(uploads.begin(), uploads.end(),
                  i.mStaging.begin() + static_cast<std::ptrdiff_t>(base));
    }

    void LightService::EndLightUploads()
    {
        auto& i = *mImpl;
        if (!i.mStagingOpen)
            return;
        i.mStagingOpen = false;

        SpinLockGuard lock(i.mLock);
        const auto    count = i.mStagingCount.load(std::memory_order_relaxed);
        const auto    n =
            std::min(count, static_cast<std::uint32_t>(i.mStaging.size()));
        for (std::uint32_t u = 0; u < n; ++u)
        {
            const auto& upload = i.mStaging[u];
            if (!upload.handle)
                continue;
            applyLightUpdate(upload.handle, upload.light);
        }
        i.mStagingCount.store(0, std::memory_order_relaxed);
    }

    void LightService::Update(std::uint32_t frameIndex,
                              const Vec3&   viewPosition,
                              const Vec3&   cameraForward)
    {
        SpinLockGuard lock(mImpl->mLock);
        auto&         i = *mImpl;
        if (frameIndex >= i.mFrameCount)
            return;

        LightUniformBuffer header   = {};
        const bool         physical = i.mUnits == LightUnits::Physical;
        header.iblIntensity = physical ? i.mPhysicalIblScale : i.mIblIntensity;
        header.exposure     = i.effectiveExposure();
        // Cel bands quantize exposed light in a Physical window.
        header.celScale =
            i.mUnits == LightUnits::Physical ? header.exposure : 1.0f;
        header.viewPosition  = Vec4(viewPosition, 1.0f);
        header.cameraForward = Vec4(cameraForward, 0.0f);
        header.fogParams     = Vec4(i.mFog.density, i.mFog.heightFalloff,
                                    i.mFog.baseHeight, i.mFog.distanceStart);
        // In lux the sun needs no 4 pi to in-scatter as much as its phase.
        header.fogColor = Vec4(
            i.mFog.color,
            physical ? i.mFog.sunInScatter / (4.0f * std::numbers::pi_v<float>)
                     : i.mFog.sunInScatter);
        header.fogEnabled = HasFlag(i.mRenderFlags, RenderFlags::Fog) ? 1u : 0u;
        header.volumeParams = Vec4(
            HasFlag(i.mRenderFlags, RenderFlags::VolumetricFog) ? 1.0f : 0.0f,
            kVolumetricNear, VolumetricFarDepth(i.mVolumetric.maxDistance),
            static_cast<float>(kVolumetricSlices));
        header.globalLightCount =
            PackLights(i.mLights, i.mAlive, i.mMaxLights, i.mRenderFlags,
                       i.mTypeFlags, i.mPacked, i);
        header.lightCount = static_cast<std::uint32_t>(i.mPacked.size());

        i.mBuffer->Copy(&header, sizeof(LightUniformBuffer),
                        frameIndex * sizeof(LightUniformBuffer));
        if (!i.mPacked.empty())
            i.mLightData->Copy(i.mPacked.data(),
                               i.mPacked.size() * sizeof(GpuLight),
                               frameIndex * i.mLightDataStride);
    }

    std::uint32_t LightService::GetLightCount() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mLightCount;
    }

    std::uint32_t LightService::GetMaxLights() const
    {
        return mImpl->mMaxLights;
    }

    bool LightService::HasLights() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mLightCount > 0;
    }

    void LightService::SetIblIntensity(const float intensity)
    {
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mIblIntensity = intensity;
    }

    float LightService::GetIblIntensity() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mIblIntensity;
    }

    void LightService::SetExposure(const float exposure)
    {
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mExposure = exposure;
    }

    float LightService::GetExposure() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->effectiveExposure();
    }

    LightUnits LightService::GetLightUnits() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mUnits;
    }

    void LightService::SetEv100(const float ev100)
    {
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mEv100 = ev100;
    }

    float LightService::GetEv100() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mEv100;
    }

    std::optional<LightServiceGpu::Sun> LightServiceGpu::GetSun(
        const LightService& lights)
    {
        auto&          i = *lights.mImpl;
        SpinLockGuard  lock(i.mLock);
        constexpr auto type =
            static_cast<std::uint32_t>(LightType::Directional);
        if (!HasFlag(i.mTypeFlags[type], LightFlags::Enabled))
            return std::nullopt;
        for (std::size_t n = 0; n < i.mLights.size(); ++n)
        {
            const auto& light = i.mLights[n];
            if (!i.mAlive[n] || light.type != LightType::Directional ||
                !HasFlag(light.flags, LightFlags::Enabled) ||
                light.intensity <= 0.0f ||
                Dot(light.direction, light.direction) <= 1e-12f)
                continue;
            return Sun { Normalize(light.direction) * -1.0f,
                         light.color * light.intensity };
        }
        return std::nullopt;
    }

    void LightServiceGpu::SetMeteredExposure(
        LightService& lights, const std::uint32_t frameIndex,
        const std::optional<float> exposure)
    {
        auto&         i = *lights.mImpl;
        SpinLockGuard lock(i.mLock);
        i.mMeteredExposure = exposure;
        if (i.mUnits != LightUnits::Physical || frameIndex >= i.mFrameCount)
            return;

        const float value = i.effectiveExposure();
        const auto  base  = frameIndex * sizeof(LightUniformBuffer);
        i.mBuffer->Copy(&value, sizeof(value),
                        base + offsetof(LightUniformBuffer, exposure));
        i.mBuffer->Copy(&value, sizeof(value),
                        base + offsetof(LightUniformBuffer, celScale));
    }

    void LightService::SetAutoExposureCompensation(const float ev)
    {
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mAutoExposureCompensationEv = ev;
    }

    float LightService::GetAutoExposureCompensation() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mAutoExposureCompensationEv;
    }

    void LightService::SetFogSettings(const FogSettings& fog)
    {
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mFog = fog;
    }

    FogSettings LightService::GetFogSettings() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mFog;
    }

    void LightService::SetVolumetricFogSettings(
        const VolumetricFogSettings& settings)
    {
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mVolumetric = settings;
    }

    VolumetricFogSettings LightService::GetVolumetricFogSettings() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mVolumetric;
    }

    void LightService::SetRenderFlags(const RenderFlags flags)
    {
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mRenderFlags = flags;
    }

    RenderFlags LightService::GetRenderFlags() const
    {
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mRenderFlags;
    }

    void LightService::SetLightTypeFlags(const LightType  type,
                                         const LightFlags flags)
    {
        const auto index = static_cast<std::uint32_t>(type);
        if (index >= 4u)
            return;
        SpinLockGuard lock(mImpl->mLock);
        mImpl->mTypeFlags[index] = flags;
    }

    LightFlags LightService::GetLightTypeFlags(const LightType type) const
    {
        const auto index = static_cast<std::uint32_t>(type);
        if (index >= 4u)
            return LightFlags::None;
        SpinLockGuard lock(mImpl->mLock);
        return mImpl->mTypeFlags[index];
    }

    void LightService::SetLightFlags(const LightHandle handle,
                                     const LightFlags  flags)
    {
        mutateLight(handle, [&](Light& light) { light.flags = flags; });
    }

    LightFlags LightService::GetLightFlags(const LightHandle handle) const
    {
        if (!handle)
            return LightFlags::None;
        SpinLockGuard       lock(mImpl->mLock);
        auto&               i     = *mImpl;
        const std::uint32_t index = handle.Index();
        if (index >= i.mAlive.size() || !i.mAlive[index])
            return LightFlags::None;
        return i.mLights[index].flags;
    }

    void LightService::Impl::createDescriptorResources()
    {
        auto& vkDevice = mDevice->Get();

        const auto       stages = vk::ShaderStageFlagBits::eVertex |
                                  vk::ShaderStageFlagBits::eFragment;
        const std::array bindings {
            vk::DescriptorSetLayoutBinding()
                .setBinding(0)
                .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(1)
                .setStageFlags(stages),
            vk::DescriptorSetLayoutBinding()
                .setBinding(1)
                .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(1)
                .setStageFlags(stages),
        };

        mLayout = vkDevice.createDescriptorSetLayout(
            vk::DescriptorSetLayoutCreateInfo().setBindings(bindings));

        const std::array poolSizes {
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eUniformBuffer)
                .setDescriptorCount(mFrameCount),
            vk::DescriptorPoolSize()
                .setType(vk::DescriptorType::eStorageBuffer)
                .setDescriptorCount(mFrameCount),
        };

        mPool = vkDevice.createDescriptorPool(
            vk::DescriptorPoolCreateInfo().setPoolSizes(poolSizes).setMaxSets(
                mFrameCount));

        auto layouts =
            std::vector<vk::DescriptorSetLayout>(mFrameCount, mLayout);

        mSets = vkDevice.allocateDescriptorSets(vk::DescriptorSetAllocateInfo()
                                                    .setDescriptorPool(mPool)
                                                    .setSetLayouts(layouts));

        for (std::uint32_t n = 0; n < mFrameCount; ++n)
        {
            const auto headerInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(mBuffer->Get())
                    .setOffset(n * sizeof(LightUniformBuffer))
                    .setRange(sizeof(LightUniformBuffer));
            const auto dataInfo =
                vk::DescriptorBufferInfo()
                    .setBuffer(mLightData->Get())
                    .setOffset(n * mLightDataStride)
                    .setRange(mLightDataStride);
            const std::array writes {
                vk::WriteDescriptorSet()
                    .setDstSet(mSets[n])
                    .setDstBinding(0)
                    .setDescriptorType(vk::DescriptorType::eUniformBuffer)
                    .setBufferInfo(headerInfo),
                vk::WriteDescriptorSet()
                    .setDstSet(mSets[n])
                    .setDstBinding(1)
                    .setDescriptorType(vk::DescriptorType::eStorageBuffer)
                    .setBufferInfo(dataInfo),
            };
            vkDevice.updateDescriptorSets(writes, nullptr);
        }
    }

} // namespace FREYA_NAMESPACE
