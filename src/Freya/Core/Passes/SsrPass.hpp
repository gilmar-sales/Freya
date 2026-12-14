#pragma once

#include "Freya/Core/Lighting/SsrMath.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"

#include <cstdint>
#include <vector>

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    /// Vulkan handles and per-frame images owned by an SsrPass, handed over
    /// by the builder.
    struct SsrResources
    {
        vk::Pipeline       traceCompute {};
        vk::PipelineLayout traceLayout {};
        vk::Pipeline       applyPipeline {};
        /// Same shader with blending off: replaces the scene (SsrRaw view).
        vk::Pipeline       applyRawPipeline {};
        vk::PipelineLayout applyLayout {};
        vk::RenderPass     applyRenderPass {};

        vk::DescriptorSetLayout traceSetLayout {}; ///< set 1 of ssr.comp
        vk::DescriptorSetLayout applySetLayout {}; ///< set 0 of ssr_apply
        vk::DescriptorPool      descriptorPool {};
        std::vector<vk::DescriptorSet> traceSets; ///< one per frame in flight
        std::vector<vk::DescriptorSet> applySets; ///< one per frame in flight

        vk::Sampler sampler {};

        /// Scene colour target of each frame, blended by the apply pass.
        std::vector<skr::Arc<Image>> sceneImages;
        /// Reflection delta of each frame, at the trace resolution.
        std::vector<skr::Arc<Image>> traceImages;
        std::vector<vk::Framebuffer> applyFramebuffers;
    };

    /**
     * @brief Screen-space reflections: a trace compute and an additive apply.
     *
     * The trace (ssr.comp) reads the lit scene and the G-buffer and writes the
     * change to the IBL specular that a reflection implies. The apply pass
     * (ssr_apply.frag) adds that change to the scene colour with ONE + ONE
     * blending. The lit scene is never read and written in the same pass.
     *
     * Each frame in flight owns its trace image and scene binding, so no
     * descriptor is updated while a frame is in flight. Resize rebuilds the
     * pass through the builder.
     */
    class SsrPass
    {
      public:
        SsrPass(const skr::Arc<Device>& device, SsrResources resources,
                vk::Extent2D renderExtent, vk::Extent2D traceExtent);

        ~SsrPass();

        SsrPass(const SsrPass&)            = delete;
        SsrPass& operator=(const SsrPass&) = delete;

        /**
         * @brief Records the trace and the apply for one frame.
         *
         * @param lightingSet The deferred lighting set of this frame (set 0):
         *        G-buffer, camera, IBL and SSAO. Must be prepared already.
         * @param params Settings. outWidth and outHeight are set here from the
         *        trace extent.
         * @param rawView Replace the scene with the reflection term instead of
         *        adding it (DeferredDebugView::SsrRaw).
         */
        void Execute(const skr::Arc<CommandPool>& commandPool,
                     std::uint32_t frameIndex, vk::DescriptorSet lightingSet,
                     SsrPushConstants params, bool rawView = false);

        [[nodiscard]] vk::Extent2D GetTraceExtent() const
        {
            return mTraceExtent;
        }

      private:
        skr::Arc<Device> mDevice;
        SsrResources     mResources;
        vk::Extent2D     mRenderExtent;
        vk::Extent2D     mTraceExtent;
    };
} // namespace FREYA_NAMESPACE
