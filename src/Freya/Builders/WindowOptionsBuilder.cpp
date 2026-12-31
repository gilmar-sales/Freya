#include "Freya/Builders/WindowOptionsBuilder.hpp"
#include "Freya/Math/Math.hpp"

#include <algorithm>

namespace FREYA_NAMESPACE
{
    WindowOptionsBuilder::WindowOptionsBuilder() :
        mWindowOptions(skr::MakeArc<WindowOptions>())
    {
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetTitle(
        const std::string& title)
    {
        mWindowOptions->title = title;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetWidth(std::uint32_t width)
    {
        mWindowOptions->width = width;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetHeight(std::uint32_t height)
    {
        mWindowOptions->height = height;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetWindowFlags(
        WindowFlags flags)
    {
        mWindowOptions->windowFlags = flags;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetVSync(bool vSync)
    {
        SetFlag(mWindowOptions->windowFlags, WindowFlags::VSync, vSync);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetFullscreen(bool fullscreen)
    {
        SetFlag(mWindowOptions->windowFlags, WindowFlags::Fullscreen,
                fullscreen);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetBorderless(bool borderless)
    {
        SetFlag(mWindowOptions->windowFlags, WindowFlags::Borderless,
                borderless);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetMaximized(const bool enabled)
    {
        SetFlag(mWindowOptions->windowFlags, WindowFlags::Maximized, enabled);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetHidden(const bool enabled)
    {
        SetFlag(mWindowOptions->windowFlags, WindowFlags::Hidden, enabled);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetResizable(const bool enabled)
    {
        SetFlag(mWindowOptions->windowFlags, WindowFlags::NotResizable,
                !enabled);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetHighPixelDensity(
        const bool enabled)
    {
        SetFlag(mWindowOptions->windowFlags, WindowFlags::LowPixelDensity,
                !enabled);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetImageCount(
        std::uint32_t imageCount)
    {
        mWindowOptions->imageCount = imageCount;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetFrameCount(
        std::uint32_t frameCount)
    {
        mWindowOptions->frameCount = frameCount;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetClearColor(
        const Vec4& clearColor)
    {
        mWindowOptions->clearColor = clearColor;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetDrawDistance(
        float drawDistance)
    {
        mWindowOptions->drawDistance = drawDistance;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetMaxLights(
        std::uint32_t maxLights)
    {
        mWindowOptions->maxLights = maxLights;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetIblIntensity(float intensity)
    {
        mWindowOptions->iblIntensity = intensity;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetExposure(float exposure)
    {
        mWindowOptions->exposure = exposure;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetLightUnits(
        const LightUnits units)
    {
        mWindowOptions->lightUnits = units;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEv100(const float ev100)
    {
        mWindowOptions->ev100 = ev100;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetLightCutoffLux(
        const float lux)
    {
        mWindowOptions->lightCutoffLux = lux;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnvironmentIlluminance(
        const float lux)
    {
        mWindowOptions->environmentIlluminance = lux;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAutoExposure(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::AutoExposure, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAutoExposureRange(
        float minEv, float maxEv)
    {
        mWindowOptions->autoExposureMinEv = minEv;
        mWindowOptions->autoExposureMaxEv = maxEv;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAutoExposureSpeeds(
        float speedUp, float speedDown)
    {
        mWindowOptions->autoExposureSpeedUp   = speedUp;
        mWindowOptions->autoExposureSpeedDown = speedDown;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAutoExposureEv100Range(
        const float minEv100, const float maxEv100)
    {
        mWindowOptions->autoExposureMinEv100 = minEv100;
        mWindowOptions->autoExposureMaxEv100 = maxEv100;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAutoExposureCompensation(
        float ev)
    {
        mWindowOptions->autoExposureCompensationEv = ev;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAmbient(const Vec3& color,
                                                           float intensity)
    {
        mWindowOptions->ambientColor     = color;
        mWindowOptions->ambientIntensity = intensity;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnvironmentMapPath(
        const std::string& path)
    {
        mWindowOptions->environmentMapPath = path;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetTonemapper(
        const Tonemapper tonemapper)
    {
        mWindowOptions->tonemapper = tonemapper;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSkyMode(const SkyMode mode)
    {
        mWindowOptions->skyMode = mode;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSkyColors(
        const Vec3& zenith, const Vec3& horizon, const Vec3& ground)
    {
        mWindowOptions->skyZenithColor  = zenith;
        mWindowOptions->skyHorizonColor = horizon;
        mWindowOptions->skyGroundColor  = ground;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSkySun(const Vec3& direction,
                                                          const float intensity)
    {
        mWindowOptions->skySunDirection = direction;
        mWindowOptions->skySunIntensity = std::max(0.0f, intensity);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSkyIntensity(
        const float intensity)
    {
        mWindowOptions->skyIntensity = std::max(0.0f, intensity);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetShadowMinVisibility(
        float minVisibility)
    {
        mWindowOptions->shadowMinVisibility = minVisibility;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetVsmSettings(
        VsmSettings settings)
    {
        ApplyVsmSettings(*mWindowOptions, settings);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetShadowQuality(
        ShadowQuality quality)
    {
        ApplyShadowQuality(*mWindowOptions, quality);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSsaoQuality(
        SsaoQuality quality)
    {
        ApplySsaoQuality(*mWindowOptions, quality);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetBloomQuality(
        BloomQuality quality)
    {
        ApplyBloomQuality(*mWindowOptions, quality);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAnimationQuality(
        AnimationQuality quality)
    {
        ApplyAnimationQuality(*mWindowOptions, quality);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAnimFlags(AnimFlags flags)
    {
        mWindowOptions->animFlags = flags;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAnimLodEnabled(bool enabled)
    {
        SetFlag(mWindowOptions->animFlags, AnimFlags::Lod, enabled);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetAnimBakeHz(float hz)
    {
        mWindowOptions->animBakeHz = std::max(1.f, hz);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetQuantizeGpuAnimJoints(
        bool enabled)
    {
        SetFlag(mWindowOptions->animFlags, AnimFlags::QuantizeJoints, enabled);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetGpuAnimClipCapacity(
        const std::uint32_t clips)
    {
        mWindowOptions->gpuAnimClipCapacity = clips;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetGpuAnimSkeletonCapacity(
        const std::uint32_t skeletons)
    {
        mWindowOptions->gpuAnimSkeletonCapacity = skeletons;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetGpuAnimBakeBytes(
        const std::uint64_t bytes)
    {
        mWindowOptions->gpuAnimBakeBytes = bytes;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetRenderFlags(
        RenderFlags flags)
    {
        mWindowOptions->renderFlags = flags;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSsaoResolutionDivisor(
        std::uint32_t divisor)
    {
        mWindowOptions->ssaoResolutionDivisor = std::max(1u, divisor);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSsaoRadius(float radius)
    {
        mWindowOptions->ssaoRadius = radius;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSsaoBias(float bias)
    {
        mWindowOptions->ssaoBias = bias;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSsaoPower(float power)
    {
        mWindowOptions->ssaoPower = power;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetDeferredDebugView(
        DeferredDebugView view)
    {
        mWindowOptions->deferredDebugView = view;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSsaoIntensity(
        float intensity)
    {
        mWindowOptions->ssaoIntensity = intensity;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetBloomResolutionDivisor(
        std::uint32_t divisor)
    {
        mWindowOptions->bloomResolutionDivisor = std::max(1u, divisor);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetBloomThreshold(
        float threshold)
    {
        mWindowOptions->bloomThreshold = std::max(0.f, threshold);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetBloomExtractScale(
        float scale)
    {
        mWindowOptions->bloomExtractScale = scale;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetBloomScatter(float scatter)
    {
        mWindowOptions->bloomScatter = std::clamp(scatter, 0.f, 1.f);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetBloomStrength(float strength)
    {
        mWindowOptions->bloomStrength = strength;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetMotionBlurShutter(
        float shutter)
    {
        mWindowOptions->motionBlurShutter = shutter;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetMotionBlurMaxPixels(
        float pixels)
    {
        mWindowOptions->motionBlurMaxPixels = pixels;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::WithReverseZ(bool value)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::ReverseZ, value);

        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetDepthPrecision(
        DepthPrecision precision)
    {
        mWindowOptions->depthPrecision = precision;

        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetHighPrecisionDepth(
        bool enabled)
    {
        mWindowOptions->depthPrecision =
            enabled ? DepthPrecision::High : DepthPrecision::Standard;

        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableShadows(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::Shadows, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableSsao(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::Ssao, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableBloom(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::Bloom, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableMotionBlur(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::MotionBlur, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableFog(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::Fog, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetFogSettings(
        const FogSettings& fog)
    {
        mWindowOptions->fog = fog;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableVolumetricFog(
        bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::VolumetricFog,
                enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetVolumetricFogSettings(
        const VolumetricFogSettings& settings)
    {
        mWindowOptions->volumetricFog = settings;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSsrSettings(
        const SsrSettings& settings)
    {
        mWindowOptions->ssr = settings;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableSsr(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::Ssr, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetEnableFxaa(bool enable)
    {
        SetFlag(mWindowOptions->renderFlags, RenderFlags::Fxaa, enable);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetUpscaler(UpscalerKind kind)
    {
        mWindowOptions->upscaler = kind;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetUpscalerQuality(
        UpscalerQuality quality)
    {
        mWindowOptions->upscalerQuality = quality;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetSharpness(float sharpness)
    {
        mWindowOptions->sharpness = sharpness;
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetMeshLodPixelRef(float pixels)
    {
        mWindowOptions->meshLodPixelRef = std::max(1.0f, pixels);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetMeshLodStep(float step)
    {
        mWindowOptions->meshLodStep = std::max(1.01f, step);
        return *this;
    }

    WindowOptionsBuilder& WindowOptionsBuilder::SetTextureMipBias(float bias)
    {
        mWindowOptions->textureMipBias = std::clamp(bias, -4.0f, 4.0f);
        return *this;
    }

    skr::Arc<WindowOptions> WindowOptionsBuilder::Build()
    {
        return mWindowOptions;
    }

} // namespace FREYA_NAMESPACE