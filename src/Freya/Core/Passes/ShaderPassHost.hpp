#pragma once

#include "Freya/Core/ShaderPass.hpp"

#include <Skirnir/Skirnir.hpp>
#include <vulkan/vulkan.hpp>

#include <vector>

namespace FREYA_NAMESPACE
{
    class Buffer;
    class Image;
    class Device;
    struct RenderFrameContext;
    struct ProjectionUniformBuffer;

    /// Mirror of the FreyaFrame block (Shaders/Include/freya_frame.inc).
    struct PassFrameData
    {
        Mat4          viewProj { 1.0f };
        Mat4          invViewProj { 1.0f };
        Mat4          motionViewProj { 1.0f };
        Mat4          prevViewProj { 1.0f };
        Vec3          cameraPos { 0.0f };
        float         time = 0.0f;
        Vec2          renderSize { 0.0f, 0.0f };
        float         prevTime    = 0.0f;
        std::uint32_t reverseZ    = 0;
        float         gridSpacing = 0.0f;
        float         gridExtent  = 0.0f;
        std::uint32_t gridCells   = 0;
        std::uint32_t queryCount  = 0;
    };

    static_assert(sizeof(PassFrameData) == 4 * 64 + 48,
                  "PassFrameData must match the scalar FreyaFrame block");

    /**
     * @brief Owns the application's shader passes and compute queries of one
     * Renderer, and their GPU resources.
     */
    class ShaderPassHost
    {
      public:
        ShaderPassHost(const skr::Arc<Device>&               device,
                       const skr::Arc<skr::ServiceProvider>& services,
                       std::uint32_t                         frameCount);
        ~ShaderPassHost();

        bool Add(const skr::Arc<ShaderPassBase>& pass, RenderFrameContext& ctx);
        void Remove(const skr::Arc<ShaderPassBase>& pass);
        bool Add(const skr::Arc<ComputeQueryBase>& query);
        void Remove(const skr::Arc<ComputeQueryBase>& query);

        /// Recreate the pipelines of @p stage (resize, hot reload).
        void Rebuild(PassStage stage, RenderFrameContext& ctx);

        void Execute(PassStage stage, RenderFrameContext& ctx);

        /// Deliver the results of @p frameIndex, whose GPU work has finished.
        void CollectQueries(std::uint32_t frameIndex);
        void RecordQueries(vk::CommandBuffer cmd, std::uint32_t frameIndex,
                           const PassFrameData& frame);
        /// The frame recorded in @p frameIndex was submitted.
        void Submitted(std::uint32_t frameIndex);

        void SetFrameSeconds(float seconds) { mFrameSeconds = seconds; }

        /// Frame data of the frame being recorded.
        PassFrameData frame;

      private:
        /// Render pass and per-frame targets shared by the passes of a stage.
        struct StageTargets
        {
            vk::RenderPass renderPass {};
            vk::Format     colorFormat = vk::Format::eUndefined;
            vk::Format     depthFormat = vk::Format::eUndefined;
            struct Slot
            {
                vk::Framebuffer framebuffer {};
                vk::ImageView   color {};
                vk::ImageView   depth {};
                skr::Arc<Image> colorCopy;
                skr::Arc<Image> depthCopy;
                bool            copiesReady = false;
            };
            std::vector<Slot> slots;
        };

        struct FrameImages
        {
            skr::Arc<Image> color;
            skr::Arc<Image> depth;
            skr::Arc<Image> velocity;
        };

        FrameImages imagesFor(PassStage stage, const RenderFrameContext& ctx,
                              std::uint32_t frameIndex) const;
        bool        ensureTargets(PassStage stage, const FrameImages& images);
        void        destroyTargets(PassStage stage);
        bool        createPipeline(ShaderPassBase& pass);
        void        destroyPipeline(ShaderPassBase& pass);
        void        destroyQuery(ComputeQueryBase& query);
        skr::Arc<Buffer> makeBuffer(int usage, std::uint64_t size) const;

        skr::Arc<Device>               mDevice;
        skr::Arc<skr::ServiceProvider> mServices;
        std::uint32_t                  mFrameCount;
        float                          mFrameSeconds = 1.0f / 60.0f;
        vk::Sampler                    mSampler {};
        StageTargets                   mTargets[2];

        std::vector<skr::Arc<ShaderPassBase>>   mPasses;
        std::vector<skr::Arc<ComputeQueryBase>> mQueries;
    };

} // namespace FREYA_NAMESPACE
