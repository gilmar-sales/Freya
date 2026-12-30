#include "Freya/Core/Upscale/Fsr3Upscaler.hpp"

// FSR is Windows-only: the runtime is amd_fidelityfx_vk.dll and the ffx-api
// headers declare __declspec(dllexport). On other platforms the whole
// backend is compiled out and the factory reports it as unavailable.
#if defined(_WIN32)

    #include "Freya/Builders/ImageBuilder.hpp"
    #include "Freya/Core/Upscale/UpscalerFactory.hpp"
    #include "Freya/Core/Vulkan/Device.hpp"
    #include "Freya/Core/Vulkan/PhysicalDevice.hpp"
    #include "Freya/Vendor/ffx_api/ffx_upscale.h"
    #include "Freya/Vendor/ffx_api/vk/ffx_api_vk.h"

    #include <cstdint>
    #include <string>
    #include <string_view>

    #ifdef _WIN32
        #ifndef WIN32_LEAN_AND_MEAN
            #define WIN32_LEAN_AND_MEAN
        #endif
        #ifndef NOMINMAX
            #define NOMINMAX
        #endif
        #include <windows.h>
    #endif

namespace FREYA_NAMESPACE
{
    namespace
    {
        /// Entry points of amd_fidelityfx_vk.dll. The DLL is loaded once per
        /// process and never unloaded: contexts may outlive a renderer.
        struct FsrRuntime
        {
            PfnFfxCreateContext  createContext  = nullptr;
            PfnFfxDestroyContext destroyContext = nullptr;
            PfnFfxQuery          query          = nullptr;
            PfnFfxDispatch       dispatch       = nullptr;

            [[nodiscard]] bool Valid() const
            {
                return createContext && destroyContext && query && dispatch;
            }
        };

    #ifdef _WIN32
        FsrRuntime LoadFsrRuntime()
        {
            FsrRuntime runtime;
            HMODULE    module = LoadLibraryW(L"amd_fidelityfx_vk.dll");
            if (!module)
                return runtime;

            runtime.createContext = reinterpret_cast<PfnFfxCreateContext>(
                GetProcAddress(module, "ffxCreateContext"));
            runtime.destroyContext = reinterpret_cast<PfnFfxDestroyContext>(
                GetProcAddress(module, "ffxDestroyContext"));
            runtime.query = reinterpret_cast<PfnFfxQuery>(
                GetProcAddress(module, "ffxQuery"));
            runtime.dispatch = reinterpret_cast<PfnFfxDispatch>(
                GetProcAddress(module, "ffxDispatch"));
            return runtime;
        }
    #else
        FsrRuntime LoadFsrRuntime()
        {
            return {};
        }
    #endif

        const FsrRuntime& Runtime()
        {
            static const FsrRuntime runtime = LoadFsrRuntime();
            return runtime;
        }

        /// Describes a 2D texture of the given format and size for ffx-api.
        FfxApiResourceDescription DescribeTexture(
            VkFormat format, Extent2D extent, std::uint32_t usage)
        {
            FfxApiResourceDescription desc {};
            desc.type     = FFX_API_RESOURCE_TYPE_TEXTURE2D;
            desc.format   = ffxApiGetSurfaceFormatVK(format);
            desc.width    = extent.width;
            desc.height   = extent.height;
            desc.depth    = 1;
            desc.mipCount = 1;
            desc.flags    = 0;
            desc.usage    = usage;
            return desc;
        }

        // The FSR runtime asks for AMD buffer markers (GPU crash-dump
        // breadcrumbs). Freya does not enable VK_AMD_buffer_marker, so these
        // are replaced by no-ops: a marker is only a diagnostic write.
        void VKAPI_CALL NoopWriteBufferMarker1(
            VkCommandBuffer, VkPipelineStageFlagBits, VkBuffer, VkDeviceSize,
            std::uint32_t)
        {
        }

        void VKAPI_CALL NoopWriteBufferMarker2(VkCommandBuffer,
                                               VkPipelineStageFlags2, VkBuffer,
                                               VkDeviceSize, std::uint32_t)
        {
        }

        void VKAPI_CALL NoopBeginDebugLabel(VkCommandBuffer,
                                            const VkDebugUtilsLabelEXT*)
        {
        }

        void VKAPI_CALL NoopEndDebugLabel(VkCommandBuffer)
        {
        }

        VkResult VKAPI_CALL
        NoopSetObjectName(VkDevice, const VkDebugUtilsObjectNameInfoEXT*)
        {
            return VK_SUCCESS;
        }

        /// Resolves a device function for the FSR runtime. The runtime asks
        /// for KHR names that are core in Vulkan 1.1+ (for example
        /// vkGetBufferMemoryRequirements2KHR), and gets the core entry point
        /// with the same signature. Returns null only for functions Freya
        /// cannot provide.
        PFN_vkVoidFunction VKAPI_CALL ResolveDeviceProc(VkDevice    device,
                                                        const char* name)
        {
            if (!name)
                return nullptr;
            const std::string_view proc(name);
            if (proc == "vkCmdWriteBufferMarkerAMD")
                return reinterpret_cast<PFN_vkVoidFunction>(
                    &NoopWriteBufferMarker1);
            if (proc == "vkCmdWriteBufferMarker2AMD")
                return reinterpret_cast<PFN_vkVoidFunction>(
                    &NoopWriteBufferMarker2);
            // Debug labels and object names are tooling metadata. The driver
            // crashes on them when VK_EXT_debug_utils is not enabled on the
            // device, so they are no-ops.
            if (proc == "vkCmdBeginDebugUtilsLabelEXT")
                return reinterpret_cast<PFN_vkVoidFunction>(
                    &NoopBeginDebugLabel);
            if (proc == "vkCmdEndDebugUtilsLabelEXT")
                return reinterpret_cast<PFN_vkVoidFunction>(&NoopEndDebugLabel);
            if (proc == "vkSetDebugUtilsObjectNameEXT")
                return reinterpret_cast<PFN_vkVoidFunction>(&NoopSetObjectName);

            if (auto fn = vkGetDeviceProcAddr(device, name))
                return fn;
            if (proc.size() > 3 && proc.substr(proc.size() - 3) == "KHR")
            {
                const std::string core(proc.substr(0, proc.size() - 3));
                return vkGetDeviceProcAddr(device, core.c_str());
            }
            return nullptr;
        }
    } // namespace

    bool Fsr3Upscaler::IsRuntimeAvailable()
    {
        return Runtime().Valid();
    }

    Fsr3Upscaler::Fsr3Upscaler(const skr::Arc<Device>& device,
                               skr::ServiceProvider&   serviceProvider,
                               const bool              reverseZ,
                               const std::uint32_t     frameCount) :
        mDevice(device), mServiceProvider(&serviceProvider),
        mReverseZ(reverseZ), mFrameCount(frameCount == 0 ? 1 : frameCount)
    {
    }

    Fsr3Upscaler::~Fsr3Upscaler()
    {
        destroyContext();
    }

    void Fsr3Upscaler::destroyContext()
    {
        if (mContext && Runtime().destroyContext)
            Runtime().destroyContext(&mContext, nullptr);
        mContext      = nullptr;
        mResetHistory = true;
    }

    void Fsr3Upscaler::Resize(const Extent2D renderExtent,
                              const Extent2D outputExtent)
    {
        destroyContext();
        mRenderExtent = renderExtent;
        mOutputExtent = outputExtent;
        mOutputs.clear();

        const auto& runtime = Runtime();
        if (!runtime.Valid() || !mDevice || !mDevice->Get())
            return;

        // One output image per frame in flight: the composite of frame N
        // must not read an image that frame N+1 is overwriting.
        auto builder = mServiceProvider->GetService<ImageBuilder>();
        for (std::uint32_t i = 0; i < mFrameCount; ++i)
        {
            mOutputs.push_back(builder->SetUsage(ImageUsage::UpscaleOutput)
                                   .SetWidth(outputExtent.width)
                                   .SetHeight(outputExtent.height)
                                   .Build());
        }

        ffxCreateBackendVKDesc backend {};
        backend.header.type  = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
        backend.header.pNext = nullptr;
        backend.vkDevice     = static_cast<VkDevice>(mDevice->Get());
        backend.vkPhysicalDevice =
            static_cast<VkPhysicalDevice>(mDevice->GetPhysicalDevice()->Get());
        backend.vkDeviceProcAddr = ResolveDeviceProc;

        ffxCreateContextDescUpscale desc {};
        desc.header.type  = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
        desc.header.pNext = &backend.header;
        // Colour is linear HDR (not tonemapped). Motion vectors are at
        // render resolution and include the projection jitter of both frames
        // (IUpscaler::MotionIncludesJitter); FSR removes it itself.
        desc.flags = static_cast<std::uint32_t>(
            FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE |
            FFX_UPSCALE_ENABLE_MOTION_VECTORS_JITTER_CANCELLATION |
            (mReverseZ ? FFX_UPSCALE_ENABLE_DEPTH_INVERTED : 0));
        desc.maxRenderSize  = { renderExtent.width, renderExtent.height };
        desc.maxUpscaleSize = { outputExtent.width, outputExtent.height };
        desc.fpMessage      = nullptr;

        const auto ret =
            runtime.createContext(&mContext, &desc.header, nullptr);
        if (ret != FFX_API_RETURN_OK)
        {
            mContext = nullptr;
            mOutputs.clear();
        }
    }

    Extent2D Fsr3Upscaler::QueryRenderExtent(
        const Extent2D outputExtent, const UpscalerQuality quality) const
    {
        // Presets the FFX mode query has no name for (XeSS-only levels) keep
        // the factor from UpscalerRenderScale.
        const auto byFactor = [&] {
            const float scale =
                UpscalerRenderScale(UpscalerKind::Fsr3, quality);
            return Extent2D {
                std::max<std::uint32_t>(
                    1u, static_cast<std::uint32_t>(std::lround(
                            static_cast<float>(outputExtent.width) * scale))),
                std::max<std::uint32_t>(
                    1u, static_cast<std::uint32_t>(std::lround(
                            static_cast<float>(outputExtent.height) * scale)))
            };
        };

        std::uint32_t mode = 0;
        switch (quality)
        {
            case UpscalerQuality::NativeAA:
                mode = 0;
                break;
            case UpscalerQuality::Quality:
                mode = 1;
                break;
            case UpscalerQuality::Balanced:
                mode = 2;
                break;
            case UpscalerQuality::Performance:
                mode = 3;
                break;
            case UpscalerQuality::UltraPerformance:
                mode = 4;
                break;
            default:
                return byFactor();
        }

        const auto& runtime = Runtime();
        if (!runtime.Valid())
            return outputExtent;

        std::uint32_t                                         renderWidth  = 0;
        std::uint32_t                                         renderHeight = 0;
        ffxQueryDescUpscaleGetRenderResolutionFromQualityMode query {};
        query.header.type =
            FFX_API_QUERY_DESC_TYPE_UPSCALE_GETRENDERRESOLUTIONFROMQUALITYMODE;
        query.displayWidth     = outputExtent.width;
        query.displayHeight    = outputExtent.height;
        query.qualityMode      = mode;
        query.pOutRenderWidth  = &renderWidth;
        query.pOutRenderHeight = &renderHeight;
        if (runtime.query(nullptr, &query.header) != FFX_API_RETURN_OK ||
            renderWidth == 0 || renderHeight == 0)
            return byFactor();
        return Extent2D { renderWidth, renderHeight };
    }

    std::uint32_t Fsr3Upscaler::JitterPhaseCount(
        const Extent2D renderExtent, const Extent2D outputExtent) const
    {
        const auto& runtime = Runtime();
        if (!runtime.Valid() || renderExtent.width == 0)
            return 0;

        std::int32_t                           count = 0;
        ffxQueryDescUpscaleGetJitterPhaseCount query {};
        query.header.type = FFX_API_QUERY_DESC_TYPE_UPSCALE_GETJITTERPHASECOUNT;
        query.renderWidth = renderExtent.width;
        query.displayWidth   = outputExtent.width;
        query.pOutPhaseCount = &count;

        if (runtime.query(nullptr, &query.header) != FFX_API_RETURN_OK)
            return 0;
        return count > 0 ? static_cast<std::uint32_t>(count) * 4u : 0;
    }

    void Fsr3Upscaler::Execute(const vk::CommandBuffer   commandBuffer,
                               const UpscaleFrameInputs& inputs)
    {
        const auto& runtime = Runtime();
        if (!mContext || !runtime.Valid() || !inputs.sceneColor ||
            !inputs.depth || !inputs.velocity)
            return;
        if (inputs.frameIndex >= mOutputs.size() ||
            !mOutputs[inputs.frameIndex])
            return;

        const auto& output = mOutputs[inputs.frameIndex];

        // Output is written as a UAV. Its previous content is not needed.
        {
            vk::ImageMemoryBarrier toGeneral {};
            toGeneral.setOldLayout(vk::ImageLayout::eUndefined)
                .setNewLayout(vk::ImageLayout::eGeneral)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setImage(output->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eAllCommands,
                vk::PipelineStageFlagBits::eComputeShader, {}, {}, {},
                toGeneral);
        }

        const auto colorFormat =
            static_cast<VkFormat>(inputs.sceneColor->GetFormat());
        const auto depthFormat =
            static_cast<VkFormat>(inputs.depth->GetFormat());
        const auto velocityFormat =
            static_cast<VkFormat>(inputs.velocity->GetFormat());

        ffxDispatchDescUpscale dispatch {};
        dispatch.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
        dispatch.commandList = static_cast<VkCommandBuffer>(commandBuffer);
        dispatch.color       = ffxApiGetResourceVK(
            static_cast<VkImage>(inputs.sceneColor->GetImage()),
            DescribeTexture(colorFormat, mRenderExtent,
                            FFX_API_RESOURCE_USAGE_READ_ONLY),
            FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.depth = ffxApiGetResourceVK(
            static_cast<VkImage>(inputs.depth->GetImage()),
            DescribeTexture(depthFormat, mRenderExtent,
                            FFX_API_RESOURCE_USAGE_DEPTHTARGET),
            FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.motionVectors = ffxApiGetResourceVK(
            static_cast<VkImage>(inputs.velocity->GetImage()),
            DescribeTexture(velocityFormat, mRenderExtent,
                            FFX_API_RESOURCE_USAGE_READ_ONLY),
            FFX_API_RESOURCE_STATE_COMPUTE_READ);
        // Translucent and billboard coverage: FSR does not reuse history
        // there (their velocity is not the surface's). Null when absent.
        if (inputs.reactiveMask)
            dispatch.reactive = ffxApiGetResourceVK(
                static_cast<VkImage>(inputs.reactiveMask->GetImage()),
                DescribeTexture(VK_FORMAT_R8_UNORM, mRenderExtent,
                                FFX_API_RESOURCE_USAGE_READ_ONLY),
                FFX_API_RESOURCE_STATE_COMPUTE_READ);
        if (inputs.transparencyComposition)
            dispatch.transparencyAndComposition = ffxApiGetResourceVK(
                static_cast<VkImage>(
                    inputs.transparencyComposition->GetImage()),
                DescribeTexture(VK_FORMAT_R8_UNORM, mRenderExtent,
                                FFX_API_RESOURCE_USAGE_READ_ONLY),
                FFX_API_RESOURCE_STATE_COMPUTE_READ);
        dispatch.output = ffxApiGetResourceVK(
            static_cast<VkImage>(output->GetImage()),
            DescribeTexture(VK_FORMAT_R16G16B16A16_SFLOAT, mOutputExtent,
                            FFX_API_RESOURCE_USAGE_UAV),
            FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);

        // jitterPixels is the shift of the image caused by the projection
        // (see ApplyJitter). FSR removes the jitter with
        // mv -= (jitterOffsetPrev - jitterOffsetCurr) on motion vectors that
        // are (previous - current), so jitterOffset must be that same shift,
        // not its negation. Checked against FidelityFX SDK 1.1.4
        // ffx_fsr3upscaler.cpp and ffx_fsr3upscaler_callbacks_hlsl.h.
        dispatch.jitterOffset = { inputs.jitterPixels.x,
                                  inputs.jitterPixels.y };
        // FSR expects motion vectors as (previous - current) in pixels, Y down
        // (FSR 3.1 guide, "Providing motion vectors"). Freya velocity already
        // is (previous - current) in render pixels, Y down (velocity.inc), so
        // the scale is 1.
        dispatch.motionVectorScale = { 1.0f, 1.0f };
        dispatch.renderSize  = { mRenderExtent.width, mRenderExtent.height };
        dispatch.upscaleSize = { mOutputExtent.width, mOutputExtent.height };
        dispatch.enableSharpening        = false;
        dispatch.sharpness               = 0.0f;
        dispatch.frameTimeDelta          = inputs.frameTimeDeltaMs;
        dispatch.preExposure             = inputs.preExposure;
        dispatch.reset                   = mResetHistory || inputs.resetHistory;
        dispatch.cameraNear              = inputs.cameraNear;
        dispatch.cameraFar               = inputs.cameraFar;
        dispatch.cameraFovAngleVertical  = inputs.cameraFovYRadians;
        dispatch.viewSpaceToMetersFactor = 1.0f;
        dispatch.flags                   = 0;

        const auto ret      = runtime.dispatch(&mContext, &dispatch.header);
        mLastDispatchResult = ret;
        mResetHistory       = ret != FFX_API_RETURN_OK;

        // Hand the output to the sampling passes (composite, bloom).
        {
            vk::ImageMemoryBarrier toSampled {};
            toSampled.setOldLayout(vk::ImageLayout::eGeneral)
                .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setImage(output->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eComputeShader,
                vk::PipelineStageFlagBits::eFragmentShader |
                    vk::PipelineStageFlagBits::eComputeShader,
                {}, {}, {}, toSampled);
        }

        // The SDK leaves the depth input in shader-read layout. Later passes
        // (translucent WBOIT) expect the depth-stencil read-only layout that
        // the billboard pass leaves it in, so restore it here.
        {
            vk::ImageMemoryBarrier restoreDepth {};
            restoreDepth.setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                .setNewLayout(vk::ImageLayout::eDepthStencilReadOnlyOptimal)
                .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                .setDstAccessMask(
                    vk::AccessFlagBits::eShaderRead |
                    vk::AccessFlagBits::eDepthStencilAttachmentRead)
                .setImage(inputs.depth->GetImage())
                .setSubresourceRange(vk::ImageSubresourceRange(
                    DepthAspectMask(inputs.depth->GetFormat()), 0, 1, 0, 1));
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eAllCommands,
                vk::PipelineStageFlagBits::eAllCommands, {}, {}, {},
                restoreDepth);
        }
    }

    skr::Arc<Image> Fsr3Upscaler::GetOutputImage(
        const std::uint32_t frameIndex) const
    {
        if (frameIndex >= mOutputs.size())
            return {};
        return mOutputs[frameIndex];
    }

} // namespace FREYA_NAMESPACE

#endif // _WIN32
