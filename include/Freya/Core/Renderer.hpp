#pragma once

#include "Freya/Core/Atmosphere.hpp"
#include "Freya/Export.hpp"

#include "Freya/Asset/SceneInstanceUpload.hpp"
#include "Freya/Core/BillboardDraw.hpp"
#include "Freya/Core/CpuCullStats.hpp"
#include "Freya/Core/DebugDraw.hpp"
#include "Freya/Core/FrameGpuTiming.hpp"
#include "Freya/Core/Limits.hpp"
#include "Freya/Core/ShaderPass.hpp"
#include "Freya/Core/UiContext.hpp"
#include "Freya/Core/UiDraw.hpp"
#include "Freya/Scene/AssetHandle.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <vector>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    struct SceneInstanceUpload;
    class RendererAdvanced;
    class ComputeContext;
    class Scene;
    class UiModelPreview;

    /**
     * @brief Per-window renderer façade (application tier).
     *
     * Canonical frame path:
     *   BeginFrame() → Camera::Apply / lights → Scene::Upload →
     *   EndFrame() or EndFrame(uiDraw).
     *
     * For frame stages, ImGui natives, cull dumps, and GPU animation, use
     * RendererAdvanced (via <Freya/Advanced.hpp>).
     */
    class FRA_API Renderer
    {
      public:
        class Impl;

        explicit Renderer(std::unique_ptr<Impl> impl);
        ~Renderer();

        Renderer(const Renderer&)            = delete;
        Renderer& operator=(const Renderer&) = delete;

        /// Main-thread compute queue for this window, created on first use.
        [[nodiscard]] skr::Arc<ComputeContext> GetCompute();

        void BeginFrame();
        void EndScene();
        void Present();

        /**
         * @brief EndScene + Present (no UI pass). Prefer this when not drawing
         * Dear ImGui into the swapchain.
         */
        void EndFrame();

        /**
         * @brief EndScene, run @p uiDraw inside the swapchain UI pass when a
         * viewport target is active, then Present.
         */
        void EndFrame(const std::function<void()>& uiDraw);

        void RebuildSwapChain();

        void                        SetShadowQuality(ShadowQuality quality);
        [[nodiscard]] ShadowQuality GetShadowQuality() const;

        /// Adjust the active preset without toggling shadows.
        void                      SetVsmSettings(VsmSettings settings);
        [[nodiscard]] VsmSettings GetVsmSettings() const;
        [[nodiscard]] VsmStats    GetVsmStats() const;

        void                      SetSsaoQuality(SsaoQuality quality);
        [[nodiscard]] SsaoQuality GetSsaoQuality() const;

        void SetDeferredDebugView(DeferredDebugView view);
        [[nodiscard]] DeferredDebugView GetDeferredDebugView() const;

        void SetSsaoRadius(float radius);
        void SetSsaoBias(float bias);
        void SetSsaoPower(float power);
        void SetSsaoIntensity(float intensity);

        [[nodiscard]] float GetSsaoRadius() const;
        [[nodiscard]] float GetSsaoBias() const;
        [[nodiscard]] float GetSsaoPower() const;
        [[nodiscard]] float GetSsaoIntensity() const;

        void                       SetBloomQuality(BloomQuality quality);
        [[nodiscard]] BloomQuality GetBloomQuality() const;

        void               SetFxaaEnabled(bool enabled);
        [[nodiscard]] bool IsFxaaEnabled() const;

        /// Turns automatic exposure on or off at runtime (RenderFlags::
        /// AutoExposure). Takes effect the next frame; while off the composite
        /// uses a 1.0 multiplier, so the image matches the disabled output.
        void               SetAutoExposure(bool enabled);
        [[nodiscard]] bool IsAutoExposureEnabled() const;
        /// Makes auto exposure jump to its target on the next frame instead
        /// of adapting, after a camera cut.
        void ResetExposure();

        /// Turns analytic height fog on or off at runtime (RenderFlags::Fog).
        /// Takes effect the next frame. Tune the look with
        /// LightService::SetFogSettings.
        void               SetFog(bool enabled);
        [[nodiscard]] bool IsFogEnabled() const;

        /// Turns froxel volumetric fog on or off at runtime
        /// (RenderFlags::VolumetricFog). Takes effect the next frame. Tune with
        /// LightService::SetVolumetricFogSettings.
        void               SetVolumetricFog(bool enabled);
        [[nodiscard]] bool IsVolumetricFogEnabled() const;

        /// Turns screen-space reflections on or off at runtime (RenderFlags::
        /// Ssr). Takes effect the next frame. Tune with WindowOptions::ssr
        /// before the renderer is created.
        void               SetSsr(bool enabled);
        [[nodiscard]] bool IsSsrEnabled() const;

        /// Switches the temporal upscaler. Rebuilds the scene resources.
        /// UpscalerKind::Fsr3 without the FSR runtime renders without
        /// upscaling.
        void                       SetUpscaler(UpscalerKind kind);
        [[nodiscard]] UpscalerKind GetUpscaler() const;

        /// True when the backend for kind can run here (its runtime loads).
        /// SetUpscaler still accepts an unavailable kind; it renders without
        /// upscaling.
        [[nodiscard]] bool IsUpscalerAvailable(UpscalerKind kind) const;

        /// Render scale preset of the upscaler. Rebuilds the scene resources.
        void SetUpscalerQuality(UpscalerQuality quality);
        [[nodiscard]] UpscalerQuality GetUpscalerQuality() const;

        /// Sharpening of the upscaler output, 0 (off) to 1. Takes effect on
        /// the next frame without rebuilding the scene resources.
        void                SetSharpness(float sharpness);
        [[nodiscard]] float GetSharpness() const;

        [[nodiscard]] WindowFlags GetVSyncFlags() const;
        [[nodiscard]] bool        GetVSync() const;
        void                      SetVSync(bool enabled);
        void                      SetWindowFlags(WindowFlags flags);

        [[nodiscard]] float GetDrawDistance() const;
        void                SetDrawDistance(float drawDistance);

        void UploadBoneMatrices(std::span<const Mat4> bones);
        // clang-format off
        void UploadBoneMatrices(std::uint32_t              boneOffset,
                                std::span<const Mat4> bones);
        // clang-format on

        /**
         * @brief Per-frame cumulative bone uploads (thread-safe Upload).
         *
         * Begin → optional Reserve → UploadBoneMatrixUploads* → End.
 *
         * Join workers before End; Begin/Reserve/End are coordinator-only.

         * * Prefer this from ECS parallel packing; UploadBoneMatrices wraps
         * Begin/Upload/End for single-thread callers.
         */
        void BeginBoneMatrixUploads();
        void ReserveBoneMatrixUploads(std::uint32_t uploadCount,
                                      std::uint32_t totalMatrices);
        // clang-format off
        void UploadBoneMatrixUploads(std::uint32_t              boneOffset,
                                     std::span<const Mat4> bones);
        // clang-format on
        void EndBoneMatrixUploads();

        void RequestPick(std::uint32_t x, std::uint32_t y);
        bool TryConsumePickResult(std::uint32_t& outEntityId);

        Mat4 MakeProjection(float fovRadians, float aspect, float near,
                            float far) const;

        void ClearProjections();
        Mat4 CalculateProjectionMatrix(float near, float far) const;

        void UpdateCamera(const Vec3& position, const Vec3& target,
                          const Vec3& up);

        void UpdateCamera(const Vec3& position, const Vec3& target,
                          const Vec3& up, float fovRadians, float nearPlane,
                          float farPlane);

        void SetAmbient(const Vec3& color, float intensity);
        /// Takes effect the next frame.
        void                     SetTonemapper(Tonemapper tonemapper);
        [[nodiscard]] Tonemapper GetTonemapper() const;

        /**
         * @brief Places a local reflection probe in one of
         * kMaxReflectionProbes slots, loading and prefiltering its
         * environment. Waits for the GPU: call it when a level loads, not
         * every frame.
         * @return false, leaving the slot as it was, for a bad slot, an empty
         * box or a file that does not load.
         */
        bool SetReflectionProbe(std::uint32_t          slot,
                                const ReflectionProbe& probe);
        void ClearReflectionProbe(std::uint32_t slot);

        void                         SetDebugDrawFlags(DebugDrawFlags flags);
        [[nodiscard]] DebugDrawFlags GetDebugDrawFlags() const;
        void                         SetDebugDrawEnabled(bool enabled);
        [[nodiscard]] bool           IsDebugDrawEnabled() const;
        [[nodiscard]] DebugDraw&     GetDebugDraw();

        [[nodiscard]] BillboardDraw& GetBillboardDraw();

        [[nodiscard]] UiDraw&    GetUiDraw();
        [[nodiscard]] UiContext& GetUiContext();

        /**
         * @brief Register a preview for ModelPreviewFrameStage (non-owning).
         * Remove waits for active Record calls; remove before destruction.

         * * Destroy on the coordinator between submitted frames, not while a

         * * frame command buffer referencing the preview is being built.

         * * Do not mutate registration from a Record callback.
         */
        void AddModelPreview(UiModelPreview* preview);
        void RemoveModelPreview(UiModelPreview* preview);

        /**
         * @brief GPU ms for each frame stage from the previous finished frame.
         * @return false when timestamp queries are unavailable or not ready.
         */
        bool PollFrameGpuTiming(FrameGpuTimingSample& out);

        /**
         * @brief Create a pass that draws with the application's shaders.
         * @return nullptr when the desc is invalid. A shader that fails to
         * load is fatal, like any startup shader.
         */
        template <ShaderData Params = NoParams>
        [[nodiscard]] skr::Arc<ShaderPass<Params>> CreatePass(
            ShaderPassDesc desc)
        {
            auto pass = skr::MakeArc<ShaderPass<Params>>(std::move(desc));
            return AddPass(pass) ? pass : skr::Arc<ShaderPass<Params>> {};
        }

        /// Passes run in the order they were added, within their stage.
        bool AddPass(const skr::Arc<ShaderPassBase>& pass);
        void RemovePass(const skr::Arc<ShaderPassBase>& pass);

        /// Create a compute query whose results are read back on the CPU.
        template <ShaderData In, ShaderData Out, ShaderData Params = NoParams>
        [[nodiscard]] skr::Arc<ComputeQuery<In, Out, Params>> CreateQuery(
            ComputeQueryDesc desc)
        {
            auto query =
                skr::MakeArc<ComputeQuery<In, Out, Params>>(std::move(desc));
            return AddQuery(query) ? query
                                   : skr::Arc<ComputeQuery<In, Out, Params>> {};
        }

        bool AddQuery(const skr::Arc<ComputeQueryBase>& query);
        void RemoveQuery(const skr::Arc<ComputeQueryBase>& query);

        /// Global wind; applies from the next frame.
        void                              SetWind(const WindSettings& wind);
        [[nodiscard]] const WindSettings& GetWind() const;
        /// Volumetric cloud layer; applies from the next frame.
        void SetClouds(const CloudSettings& clouds);
        [[nodiscard]] const CloudSettings& GetClouds() const;
        /// Weather zones of the cloud layer (at most kMaxCloudRegions).
        void SetCloudRegions(std::span<const CloudRegion> regions);

        /// Time the shader passes see (freya.time), in seconds. Starts at 0
        /// with the renderer; set it to drive them from the game clock.
        void                SetPassTime(float seconds);
        [[nodiscard]] float GetPassTime() const;

        [[nodiscard]] std::uint32_t GetCurrentFrameIndex() const;
        [[nodiscard]] std::uint32_t GetFrameCount() const;

        /**
         * @brief Per-frame cumulative scene upload (thread-safe Upload).
         *
         * Begin → optional Reserve → Upload(span)* from any threads →
         * End.

         * * Join all workers before End; Begin/Reserve/End are
         * coordinator-only.
         * Prefer Scene::Upload for retained lists;
         * use this trio from ECS parallel chunk packing.
         * Called before BeginFrame, the upload reaches the GPU in BeginFrame;
         * the same holds for Scene::Upload and the bone matrix uploads.
         */
        void BeginSceneInstances();
        void ReserveSceneInstances(std::uint32_t count);
        void UploadSceneInstances(std::span<const SceneInstanceUpload> uploads);
        void EndSceneInstances();

        /**
         * @brief Static batches: instances that stay on the GPU until they
         * change, for geometry that rarely moves (terrain, vegetation). The
         * per-frame upload neither copies nor re-expands them.
         *
         * - Coordinator thread only. A change takes effect at the next
         *   EndSceneInstances or Scene::Upload, so keep calling one of them
         *   every frame.
         * - An empty batch is valid. Update replaces the whole batch and may
         *   change its size.
         * - A null, stale or foreign handle makes these calls return false
         *   (or a null handle) without effect.
         * - Batches are rigid: boneOffset is forced to kNoSkin and Skinned is
         *   removed.
         * - Batches never produce object motion vectors, even when Update
         *   moves them.
         * - A batch belongs to this renderer (window). It is lost with the
         *   renderer, so create it again after the device is recreated.
         * - Update or destroy a batch before destroying the meshes or
         *   materials it uses.
         */
        [[nodiscard]] StaticInstancesHandle CreateStaticInstances(
            std::span<const SceneInstanceUpload> instances);
        bool UpdateStaticInstances(
            StaticInstancesHandle                handle,
            std::span<const SceneInstanceUpload> instances);
        bool SetStaticInstancesVisible(StaticInstancesHandle handle,
                                       bool                  visible);
        bool DestroyStaticInstances(StaticInstancesHandle handle);

        /**
         * @brief Coarse CPU frustum culling of the static batches, off by
         * default. The GPU cull then only tests the blocks in view. It pays
         * off with hundreds of thousands of instances; with tens of
         * thousands it can cost more than it saves, so measure with
         * PollFrameGpuTiming. Takes effect at the next EndSceneInstances or
         * Scene::Upload.
         */
        void               SetCpuCulling(bool enabled);
        [[nodiscard]] bool IsCpuCullingEnabled() const;

        /// What the CPU culling did for the last camera view.
        [[nodiscard]] CpuCullStats GetCpuCullStats() const;

      private:
        /// Defined by the tests, to check the frame synchronization state.
        friend struct RendererTestAccess;

        friend class RendererBuilder;
        friend class RendererAdvanced;
        friend class Scene;
        friend class AbstractApplication;

        void CommitSceneFrame();

        [[nodiscard]] Impl*       ImplPtr() { return mImpl.get(); }
        [[nodiscard]] const Impl* ImplPtr() const { return mImpl.get(); }

        std::unique_ptr<Impl> mImpl;
    };

} // namespace FREYA_NAMESPACE
