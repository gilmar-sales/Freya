#include "Freya/Builders/FreyaOptionsBuilder.hpp"

#include <algorithm>

namespace FREYA_NAMESPACE
{
    FreyaOptionsBuilder::FreyaOptionsBuilder() :
        mFreyaOptions(skr::MakeArc<FreyaOptions>())
    {
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetTitle(const std::string& title)
    {
        mFreyaOptions->title = title;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetWidth(std::uint32_t width)
    {
        mFreyaOptions->width = width;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetHeight(std::uint32_t height)
    {
        mFreyaOptions->height = height;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetWindowFlags(WindowFlags flags)
    {
        mFreyaOptions->windowFlags = flags;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetVSync(bool vSync)
    {
        SetFlag(mFreyaOptions->windowFlags, WindowFlags::VSync, vSync);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetFullscreen(bool fullscreen)
    {
        SetFlag(mFreyaOptions->windowFlags, WindowFlags::Fullscreen,
                fullscreen);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetBorderless(bool borderless)
    {
        SetFlag(mFreyaOptions->windowFlags, WindowFlags::Borderless,
                borderless);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetFrameCount(
        std::uint32_t frameCount)
    {
        mFreyaOptions->frameCount = frameCount;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetClearColor(
        const glm::vec4& clearColor)
    {
        mFreyaOptions->clearColor = clearColor;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetDrawDistance(
        float drawDistance)
    {
        mFreyaOptions->drawDistance = drawDistance;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetMaxLights(
        std::uint32_t maxLights)
    {
        mFreyaOptions->maxLights = maxLights;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetIblIntensity(float intensity)
    {
        mFreyaOptions->iblIntensity = intensity;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetExposure(float exposure)
    {
        mFreyaOptions->exposure = exposure;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAutoExposure(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::AutoExposure, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAutoExposureRange(float minEv,
                                                                   float maxEv)
    {
        mFreyaOptions->autoExposureMinEv = minEv;
        mFreyaOptions->autoExposureMaxEv = maxEv;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAutoExposureSpeeds(
        float speedUp, float speedDown)
    {
        mFreyaOptions->autoExposureSpeedUp   = speedUp;
        mFreyaOptions->autoExposureSpeedDown = speedDown;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAutoExposureCompensation(
        float ev)
    {
        mFreyaOptions->autoExposureCompensationEv = ev;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAmbient(const glm::vec3& color,
                                                         float intensity)
    {
        mFreyaOptions->ambientColor     = color;
        mFreyaOptions->ambientIntensity = intensity;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnvironmentMapPath(
        const std::string& path)
    {
        mFreyaOptions->environmentMapPath = path;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetShadowMinVisibility(
        float minVisibility)
    {
        mFreyaOptions->shadowMinVisibility = minVisibility;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetShadowQuality(
        ShadowQuality quality)
    {
        ApplyShadowQuality(*mFreyaOptions, quality);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSsaoQuality(
        SsaoQuality quality)
    {
        ApplySsaoQuality(*mFreyaOptions, quality);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetBloomQuality(
        BloomQuality quality)
    {
        ApplyBloomQuality(*mFreyaOptions, quality);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAnimationQuality(
        AnimationQuality quality)
    {
        ApplyAnimationQuality(*mFreyaOptions, quality);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAnimFlags(AnimFlags flags)
    {
        mFreyaOptions->animFlags = flags;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAnimLodEnabled(bool enabled)
    {
        SetFlag(mFreyaOptions->animFlags, AnimFlags::Lod, enabled);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetAnimBakeHz(float hz)
    {
        mFreyaOptions->animBakeHz = std::max(1.f, hz);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetQuantizeGpuAnimJoints(
        bool enabled)
    {
        SetFlag(mFreyaOptions->animFlags, AnimFlags::QuantizeJoints, enabled);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetGpuAnimClipCapacity(
        const std::uint32_t clips)
    {
        mFreyaOptions->gpuAnimClipCapacity = clips;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetGpuAnimBakeBytes(
        const std::uint64_t bytes)
    {
        mFreyaOptions->gpuAnimBakeBytes = bytes;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetRenderFlags(RenderFlags flags)
    {
        mFreyaOptions->renderFlags = flags;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSsaoResolutionDivisor(
        std::uint32_t divisor)
    {
        mFreyaOptions->ssaoResolutionDivisor = std::max(1u, divisor);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSsaoRadius(float radius)
    {
        mFreyaOptions->ssaoRadius = radius;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSsaoBias(float bias)
    {
        mFreyaOptions->ssaoBias = bias;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSsaoPower(float power)
    {
        mFreyaOptions->ssaoPower = power;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetDeferredDebugView(
        DeferredDebugView view)
    {
        mFreyaOptions->deferredDebugView = view;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSsaoIntensity(float intensity)
    {
        mFreyaOptions->ssaoIntensity = intensity;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetBloomResolutionDivisor(
        std::uint32_t divisor)
    {
        mFreyaOptions->bloomResolutionDivisor = std::max(1u, divisor);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetBloomThreshold(float threshold)
    {
        mFreyaOptions->bloomThreshold = threshold;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetBloomExtractScale(float scale)
    {
        mFreyaOptions->bloomExtractScale = scale;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetBloomStrength(float strength)
    {
        mFreyaOptions->bloomStrength = strength;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetMotionBlurShutter(
        float shutter)
    {
        mFreyaOptions->motionBlurShutter = shutter;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetMotionBlurMaxPixels(
        float pixels)
    {
        mFreyaOptions->motionBlurMaxPixels = pixels;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::WithReverseZ(bool value)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::ReverseZ, value);

        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetDepthPrecision(
        DepthPrecision precision)
    {
        mFreyaOptions->depthPrecision = precision;

        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetHighPrecisionDepth(
        bool enabled)
    {
        mFreyaOptions->depthPrecision =
            enabled ? DepthPrecision::High : DepthPrecision::Standard;

        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetShaderRoot(
        const std::string& shaderRoot)
    {
        mFreyaOptions->shaderRoot = shaderRoot;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetShaderSourceRoot(
        const std::string& shaderSourceRoot)
    {
        mFreyaOptions->shaderSourceRoot = shaderSourceRoot;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetShaderHotReload(bool enabled)
    {
        mFreyaOptions->shaderHotReload = enabled;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetPipelineCacheData(
        std::span<const std::byte> data)
    {
        mFreyaOptions->pipelineCacheData.assign(data.begin(), data.end());
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetPipelineCachePath(
        const std::string& path)
    {
        mFreyaOptions->pipelineCachePath = path;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetDebugForceDeviceLostFrame(
        const std::uint32_t frame)
    {
        mFreyaOptions->debugForceDeviceLostFrame = frame;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableShadows(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::Shadows, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableSsao(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::Ssao, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableBloom(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::Bloom, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableMotionBlur(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::MotionBlur, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableFog(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::Fog, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetFogSettings(
        const FogSettings& fog)
    {
        mFreyaOptions->fog = fog;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableVolumetricFog(
        bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::VolumetricFog, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetVolumetricFogSettings(
        const VolumetricFogSettings& settings)
    {
        mFreyaOptions->volumetricFog = settings;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSsrSettings(
        const SsrSettings& settings)
    {
        mFreyaOptions->ssr = settings;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableSsr(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::Ssr, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetEnableFxaa(bool enable)
    {
        SetFlag(mFreyaOptions->renderFlags, RenderFlags::Fxaa, enable);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetUpscaler(UpscalerKind kind)
    {
        mFreyaOptions->upscaler = kind;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetUpscalerQuality(
        UpscalerQuality quality)
    {
        mFreyaOptions->upscalerQuality = quality;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetSharpness(float sharpness)
    {
        mFreyaOptions->sharpness = sharpness;
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetMeshLodPixelRef(float pixels)
    {
        mFreyaOptions->meshLodPixelRef = std::max(1.0f, pixels);
        return *this;
    }

    FreyaOptionsBuilder& FreyaOptionsBuilder::SetMeshLodStep(float step)
    {
        mFreyaOptions->meshLodStep = std::max(1.01f, step);
        return *this;
    }

    skr::Arc<FreyaOptions> FreyaOptionsBuilder::Build()
    {
        return mFreyaOptions;
    }

} // namespace FREYA_NAMESPACE