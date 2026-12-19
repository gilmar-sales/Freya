#pragma once

#include "Freya/Export.hpp"

#include "Freya/Core/LightService.hpp"
#include "Freya/Events/Mouse.hpp"
#include "Freya/Scene/AssetHandle.hpp"
#include "Freya/Scene/Scene.hpp"

#include <Skirnir/Skirnir.hpp>

#include <cstdint>
#include <memory>
#include <optional>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    class CommandPool;
    class PostProcess;
    class SwapChain;
    class TexturePool;

    /**
     * @brief Orbit / auto-rotate controls for UiModelPreview.
     *
     * Yaw/pitch used by Record may be updated from the UI thread via
     * FeedMouse* / SetOrbit; Record uses a synchronized configuration
     * snapshot.
     */
    struct UiModelPreviewOrbit
    {
        bool        enabled     = true;
        MouseButton dragButton  = MouseButton::Left;
        float       sensitivity = 0.25f;
        float       yawDeg      = 30.f;
        float       pitchDeg    = -10.f;
        float       minPitch    = -80.f;
        float       maxPitch    = 80.f;
        float       distance    = 2.5f;
        bool        autoRotate  = false;
        float       autoSpeed   = 25.f; ///< deg/s
        glm::vec3   target { 0.f, 0.75f, 0.f };
        float       fovDegrees = 45.f;
        float       nearPlane  = 0.1f;
        float       farPlane   = 50.f;

        /// Orbit camera up vector (must not be parallel to the view dir).
        glm::vec3 up { 0.f, 1.f, 0.f };
        /// Orthographic projection instead of perspective. orthoHeight is
        /// the visible world-space height; width follows the aspect ratio.
        bool  orthographic = false;
        float orthoHeight  = 2.f;

        /// Explicit matrices bypass the orbit camera. customProjection must
        /// already follow the Vulkan convention (depth 0..1, Y flipped) and
        /// the window's ReverseZ setting. Either may be set on its own: the
        /// other one still comes from the orbit parameters.
        std::optional<glm::mat4> customView;
        std::optional<glm::mat4> customProjection;

        [[nodiscard]] float ClampPitch(float pitch) const
        {
            return pitch < minPitch   ? minPitch
                   : pitch > maxPitch ? maxPitch
                                      : pitch;
        }
    };

    /**
     * @brief Per-preview look: post-processing, ambient and background.
     *
     * Every optional that is empty falls back to the window's
     * WindowOptions (renderFlags, ambientColor/ambientIntensity,
     * clearColor), so a default-constructed look keeps the old behavior.
     */
    struct UiModelPreviewLook
    {
        std::optional<bool>      ssao;  ///< RenderFlags::Ssao override
        std::optional<bool>      bloom; ///< RenderFlags::Bloom override
        std::optional<bool>      shadows; ///< RenderFlags::Shadows override
        std::optional<float>     ssaoRadius;
        std::optional<float>     ssaoBias;
        std::optional<float>     ssaoPower;
        std::optional<float>     ssaoIntensity;
        std::optional<glm::vec3> ambientColor;
        std::optional<float>     ambientIntensity;
        /// Composite clear color (RGBA). Alpha 0 keeps the panel transparent.
        std::optional<glm::vec4> background;
    };

    /**
     * @brief Mini deferred+shadow preview into a panel-sized RenderTarget.
     *
     * Register with Renderer::AddModelPreview so ModelPreviewFrameStage
     * calls Record before ScreenUi. Texture() is a live bindless handle for
     * UiDraw::Image. CaptureSnapshot copies LDR pixels into a static
     * TexturePool-owned handle (HUD portrait, etc.).
     *
     * Post-process, ambient and background default to WindowOptions
     * (RenderFlags::Ssao / Bloom, ambient*, clearColor) and can be
     * overridden per preview through UiModelPreviewLook / SetLook.
     * Camera: orbit (perspective or orthographic) or explicit matrices
     * via UiModelPreviewOrbit.
     *
     * Threading: Record only from the frame stage (render thread). Orbit
     * FeedMouse / SetOrbit from the UI thread. CaptureSnapshot from
     * main/render thread after at least one Record.
     */
    class FRA_API UiModelPreview
    {
      public:
        UiModelPreview(const skr::Arc<skr::ServiceProvider>& serviceProvider,
                       TexturePool&                          texturePool,
                       glm::uvec2 extent = { 512, 512 });

        ~UiModelPreview();

        UiModelPreview(const UiModelPreview&)            = delete;
        UiModelPreview& operator=(const UiModelPreview&) = delete;

        // Coordinator-only, between frames (no unsubmitted Record commands).
        void Resize(glm::uvec2 extent);

        [[nodiscard]] TextureHandle Texture() const;
        [[nodiscard]] glm::uvec2    Extent() const;

        // Snapshot by value: modify a copy, then publish with SetOrbit.
        [[nodiscard]] UiModelPreviewOrbit Orbit() const;
        void SetOrbit(const UiModelPreviewOrbit& orbit);

        // Same snapshot/publish pattern as Orbit. Safe from the UI thread;
        // post passes are created/destroyed on the next Record.
        [[nodiscard]] UiModelPreviewLook Look() const;
        void SetLook(const UiModelPreviewLook& look);

        /**
         * @brief Run a custom PostProcess (PostProcessBuilder) on this
         * preview's HDR scene color, after lighting and before bloom.
         *
         * Effects run in insertion order, and their material masks
         * (BindMaterial) match the preview's own G-buffer. Use a dedicated
         * PostProcess instance per preview: sharing one with the main
         * renderer (or another preview) makes it rebuild on every extent
         * switch. Coordinator-only, between frames, like Resize.
         */
        void AddPostProcess(skr::Arc<PostProcess> effect);
        bool RemovePostProcess(const skr::Arc<PostProcess>& effect);
        void ClearPostProcesses();

        Scene&                     PreviewScene();
        [[nodiscard]] const Scene& PreviewScene() const;

        LightService&                     Lights();
        [[nodiscard]] const LightService& Lights() const;

        void FeedMouseMove(float deltaX, float deltaY);
        void FeedMouseButton(MouseButton button, bool down);
        void SetFrameDelta(float dt);

        /**
         * @brief When false, Record is a no-op (keeps last RT contents).
         * Use to avoid running the mini deferred stack while the panel
         * is hidden.
         */
        void               SetActive(bool active);
        [[nodiscard]] bool IsActive() const;

        /**
         * @brief Record shadow + deferred + composite into the preview RT.
         * Called by ModelPreviewFrameStage.
         */
        void Record(const skr::Arc<CommandPool>& commandPool,
                    const skr::Arc<SwapChain>&   swapChain,
                    std::uint32_t                frameIndex);

        /**
         * @brief GPU readback of the LDR RT into a static TextureHandle.
         * @param size Optional downscale (0 = full RT extent).
         */
        TextureHandle CaptureSnapshot(TexturePool& pool, glm::uvec2 size = {});

      private:
        struct Impl;
        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
