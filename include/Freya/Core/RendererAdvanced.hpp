#pragma once

#include "Freya/Export.hpp"

/**
 * @file RendererAdvanced.hpp
 * @brief Advanced Renderer surface (plugins, UI natives, GPU anim, dumps).
 */

#include "Freya/Asset/SceneInstanceUpload.hpp"
#include "Freya/Core/GpuAnimationSystem.hpp"
#include "Freya/Core/IFrameStage.hpp"
#include "Freya/Core/Renderer.hpp"
#include "Freya/Core/RendererUi.hpp"
#include "Freya/Debug/CullFrameDump.hpp"

#include <span>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    /**
     * @brief Advanced operations on a Renderer (frame stages, RHI escapes,
     * ImGui, cull dumps, GPU animation, raw instance upload).
     */
    class FRA_API RendererAdvanced
    {
      public:
        explicit RendererAdvanced(Renderer& renderer) : mRenderer(renderer) {}

        void UploadSceneInstances(std::span<const SceneInstanceUpload> uploads);

        /**
         * @brief Append while BeginSceneInstances…EndSceneInstances is open.
         *
         * Prefer Renderer::BeginSceneInstances / Reserve / Upload / End.
         */
        void BeginSceneInstances();
        void ReserveSceneInstances(std::uint32_t count);
        void EndSceneInstances();

        void RequestCullFrameDump();
        bool TryConsumeCullFrameDump(CullFrameSnapshot& out);

        bool InsertFrameStage(const char* beforeName, FrameStagePtr stage);
        bool ReplaceFrameStage(const char* name, FrameStagePtr stage);

        [[nodiscard]] void* NativeCommandBuffer();
        [[nodiscard]] void* NativeDevice();

        [[nodiscard]] bool BeginUI();
        void               EndUI();

        [[nodiscard]] ImGuiNativeHandles GetImGuiNativeHandles();
        [[nodiscard]] ImGuiViewportImage GetViewportImage();

        [[nodiscard]] bool SetViewportTarget(std::uint32_t width,
                                             std::uint32_t height);
        void               ClearOutputTarget();

        /**
         * @brief Record and present a whole frame of this renderer that only
         * shows @p source's viewport target, scaled to this window. No scene
         * pass runs. Use it to mirror a game view into a second window.
         *
         * Call between frames, after @p source submitted its own.
         *
         * @return false (nothing presented) when @p source has no viewport
         * target, this window has no drawable area, or its surface cannot be a
         * transfer destination.
         */
        [[nodiscard]] bool PresentViewportOf(Renderer& source);

        /**
         * @brief Copy the next presented frame of the viewport target to the
         * CPU, without stalling the GPU.
         * @return false when no viewport target is set. A request made while
         * another is in progress joins it.
         */
        [[nodiscard]] bool RequestViewportCapture();

        /**
         * @brief Take the requested capture. Poll once per frame: it is ready
         * when the copied frame retires.
         */
        [[nodiscard]] bool TryConsumeViewportCapture(ViewportCapture& out);

        [[nodiscard]] GpuAnimationSystem&       GpuAnimation();
        [[nodiscard]] const GpuAnimationSystem& GpuAnimation() const;

      private:
        Renderer& mRenderer;
    };

    [[nodiscard]] inline RendererAdvanced Advanced(Renderer& renderer)
    {
        return RendererAdvanced { renderer };
    }

} // namespace FREYA_NAMESPACE
