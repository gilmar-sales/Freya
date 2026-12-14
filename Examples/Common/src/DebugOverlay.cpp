#include <FreyaExamples/CullFrameDumpIo.hpp>
#include <FreyaExamples/DebugOverlay.hpp>

#include <Freya/Advanced.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <span>
#include <string_view>

namespace FreyaExamples
{
    namespace
    {
        constexpr const char* kFontPath =
            "./Resources/Fonts/NotoSans-Regular.ttf";

        constexpr std::array<std::string_view, 5> kQualityItems = {
            "Low", "Medium", "High", "Ultra", "Off"
        };

        // Upscaler backend, in combo order (index -> kind).
        constexpr std::array<fra::UpscalerKind, 3> kBackendKinds = {
            fra::UpscalerKind::None, fra::UpscalerKind::Fsr3,
            fra::UpscalerKind::Xess
        };

        // Upscaler render scale presets, in fra::UpscalerQuality order.
        constexpr std::array<std::string_view, 7> kUpscaleQualityItems = {
            "Native AA", "Ultra Quality Plus", "Ultra Quality",    "Quality",
            "Balanced",  "Performance",        "Ultra Performance"
        };

        // Auto exposure combo, in index order (0 = off, 1 = on).
        constexpr std::array<std::string_view, 2> kAutoExposureItems = {
            "Off", "On"
        };

        // Fog combo, same index order as kAutoExposureItems.
        constexpr std::array<std::string_view, 2> kFogItems = { "Off", "On" };

        constexpr std::array<std::string_view, 14> kDebugViews = {
            "Lit",       "Albedo",       "Normal",      "Depth",
            "Roughness", "Metalness",    "Material AO", "Material ID",
            "Velocity",  "SSAO Blurred", "SSAO Raw",    "Shadows",
            "Emissive",  "SSR Raw"
        };

        // Window content metrics (logical px; the overlay UI runs at the
        // host UI scale).
        constexpr float kWindowW    = 400.f;
        constexpr float kContentW   = kWindowW - 36.f;
        constexpr float kRowH       = 30.f;
        constexpr float kHeaderH    = 38.f;
        constexpr float kWrapWidth  = kContentW - 8.f;
        constexpr float kSliderH    = 24.f;
        constexpr float kSliderRowH = 58.f;

        template <typename... Args>
        std::string Format(const char* fmt, Args... args)
        {
            char buf[256];
            std::snprintf(buf, sizeof(buf), fmt, args...);
            return buf;
        }

        // Two-column "label  value" row (the UI font is proportional).
        void StatRow(fra::UiContext& ui, std::string_view id,
                     std::string_view label, const std::string& value)
        {
            float widths[] = { 200.f, 150.f };
            ui.BeginColumns(id, 2, widths);
            ui.Label(label, 14.f);
            ui.NextColumn();
            ui.Label(value, 14.f);
            ui.EndColumns();
        }

        // Quality combo with a caption row. Returns true when changed.
        bool QualityCombo(fra::UiContext& ui, std::string_view id, int* value)
        {
            ui.Label(id, 14.f);
            return ui.ComboBox(id,
                               std::span<const std::string_view>(kQualityItems),
                               value, { kContentW, 30.f });
        }

        // Backend combo. A backend whose runtime is missing stays selectable
        // but is marked: the renderer then runs without upscaling. Returns true
        // when changed.
        bool BackendCombo(fra::UiContext& ui, const fra::Renderer& renderer,
                          int* value)
        {
            const auto label =
                [&renderer](fra::UpscalerKind kind, const char* name) {
                    std::string text = name;
                    if (kind != fra::UpscalerKind::None &&
                        !renderer.IsUpscalerAvailable(kind))
                        text += " (unavailable)";
                    return text;
                };
            const std::array<std::string, 3> labels = {
                label(fra::UpscalerKind::None, "Off"),
                label(fra::UpscalerKind::Fsr3, "AMD FSR 3.1"),
                label(fra::UpscalerKind::Xess, "Intel XeSS"),
            };
            const std::array<std::string_view, 3> items = {
                labels[0], labels[1], labels[2]
            };
            ui.Label("Upscaler", 14.f);
            return ui.ComboBox("Upscaler",
                               std::span<const std::string_view>(items), value,
                               { kContentW, 30.f });
        }

        // Upscaler render scale combo. Returns true when changed.
        bool UpscaleQualityCombo(fra::UiContext& ui, int* value)
        {
            ui.Label("Upscale quality", 14.f);
            return ui.ComboBox(
                "Upscale quality",
                std::span<const std::string_view>(kUpscaleQualityItems), value,
                { kContentW, 30.f });
        }
    } // namespace

    DebugOverlay::~DebugOverlay()
    {
        Shutdown();
    }

    bool DebugOverlay::Init(fra::Renderer&                        renderer,
                            fra::Window&                          window,
                            const skr::Arc<skr::ServiceProvider>& services)
    {
        (void) window;
        if (mInitialized)
            return true;

        mEvents       = services->GetService<fra::EventManager>();
        auto textures = services->GetService<fra::TexturePool>();
        if (!mEvents || !textures)
        {
            std::fprintf(stderr, "DebugOverlay: missing engine services\n");
            return false;
        }

        mFont = fra::FontAtlas::Create(*textures, kFontPath);
        if (!mFont.Valid())
            std::fprintf(stderr, "DebugOverlay: failed to load %s\n",
                         kFontPath);

        mRenderer = &renderer;
        mUi.SetDraw(renderer.GetUiContext().GetDraw());
        mUi.BindEvents(*mEvents);

        mEvents->Subscribe<fra::KeyReleasedEvent>(
            [this, alive = mAlive](const fra::KeyReleasedEvent& event) {
                if (*alive && mInitialized && event.key == fra::KeyCode::F1)
                    mEnabled = !mEnabled;
            });

        mLastDraw    = std::chrono::steady_clock::now();
        mInitialized = true;
        return true;
    }

    void DebugOverlay::Shutdown()
    {
        if (mInitialized && mEvents)
            mUi.UnbindEvents(*mEvents);
        *mAlive            = false;
        mInitialized       = false;
        mRenderer          = nullptr;
        mEvents            = nullptr;
        mPendingVSync      = false;
        mPendingVSyncValue = false;
        mPendingRebuild    = false;
    }

    void DebugOverlay::applyPendingSwapchainChanges()
    {
        if (!mRenderer)
            return;

        if (mPendingVSync)
        {
            mPendingVSync = false;
            // Between frames: no open command buffer, safe to rebuild.
            if (mRenderer->GetVSync() != mPendingVSyncValue)
                mRenderer->SetVSync(mPendingVSyncValue);
        }

        if (mPendingRebuild)
        {
            mPendingRebuild = false;
            mRenderer->RebuildSwapChain();
        }
    }

    void DebugOverlay::BeginFrame()
    {
        if (!mInitialized)
            return;
        applyPendingSwapchainChanges();
    }

    void DebugOverlay::MarkUpdateStart()
    {
        mUpdateStart = std::chrono::steady_clock::now();
    }

    float DebugOverlay::ElapsedUpdateMs() const
    {
        using Ms = std::chrono::duration<float, std::milli>;
        return Ms(std::chrono::steady_clock::now() - mUpdateStart).count();
    }

    bool DebugOverlay::WantsCaptureMouse() const
    {
        return mInitialized && mEnabled && mUi.WantCaptureMouse();
    }

    bool DebugOverlay::WantsCaptureKeyboard() const
    {
        return mInitialized && mEnabled && mUi.WantCaptureKeyboard();
    }

    void DebugOverlay::Draw(fra::Renderer&     renderer,
                            fra::WindowOptions& options,
                            const float        cpuFrameMs,
                            const float        cpuUpdateMs,
                            fra::LightService* lights)
    {
        if (!mInitialized || !mEnabled)
            return;

        const auto  now = std::chrono::steady_clock::now();
        const float dt =
            std::clamp(std::chrono::duration<float>(now - mLastDraw).count(),
                       1e-4f, 0.25f);
        mLastDraw = now;

        // The renderer scales the whole shared UiDraw queue with its own
        // context's scale. Using the same reference size and framebuffer
        // extent gives this context the same (resolution-relative) scale, so
        // the overlay follows 4K / HiDPI like the game UI does.
        const glm::uvec2 fb { std::max(options.width, 1u),
                              std::max(options.height, 1u) };
        mUi.SetDraw(renderer.GetUiContext().GetDraw());
        mUi.SetReferenceSize(renderer.GetUiContext().ReferenceSize());
        mUi.Style().font = mFont.Valid() ? &mFont : nullptr;

        auto& ui = mUi;
        ui.Begin(dt, fb);

        drawFrameWindow(renderer, options, cpuFrameMs, cpuUpdateMs);
        drawSettingsWindow(renderer, options, lights);

        ui.End();

        pollCullFrameDump(renderer);
    }

    void DebugOverlay::drawFrameWindow(fra::Renderer&           renderer,
                                       const fra::WindowOptions& options,
                                       const float              cpuFrameMs,
                                       const float              cpuUpdateMs)
    {
        auto& ui = mUi;

        const float winH = std::clamp(ui.LogicalSize().y - 24.f, 200.f, 460.f);

        fra::UiWindowOpts winOpts {};
        winOpts.defaultPos = {
            std::max(12.f, ui.LogicalSize().x - kWindowW - 12.f), 12.f
        };
        winOpts.defaultSize = { kWindowW, winH };
        winOpts.closable    = false;

        float contentH = 0.f;
        if (ui.BeginWindow("freya_frame", "Frame Stats", { kWindowW, winH },
                           winOpts))
        {
            ui.BeginScrollView("freya_frame_scroll",
                               { kWindowW - 16.f, winH - 48.f },
                               mLastFrameContentH);

            // ---- Timing -------------------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("frm_timing", "Timing", true))
            {
                StatRow(ui, "t_cpu", "CPU frame",
                        Format("%.2f ms (%.1f FPS)", cpuFrameMs,
                               cpuFrameMs > 1e-3f ? 1000.f / cpuFrameMs : 0.f));
                StatRow(ui, "t_upd", "CPU update",
                        Format("%.2f ms", cpuUpdateMs));
                contentH += 2 * 24.f;

                fra::FrameGpuTimingSample gpu {};
                if (renderer.PollFrameGpuTiming(gpu) && gpu.enabled)
                {
                    StatRow(ui, "t_gpu", "GPU total",
                            Format("%.2f ms", gpu.totalGpuMs));
                    ui.Separator();
                    contentH += 24.f + 12.f;
                    for (std::uint32_t i = 0; i < gpu.stageCount; ++i)
                    {
                        StatRow(ui, Format("t_stage%u", i), gpu.stages[i].name,
                                Format("%.2f ms", gpu.stages[i].gpuMs));
                        contentH += 24.f;
                    }
                }
                else
                {
                    ui.Label("GPU timestamps: warming up / unavailable", 13.f);
                    contentH += 24.f;
                }
                ui.TextWrapped(
                    "GPU times are Vulkan timestamp deltas per frame stage "
                    "(desktop). Not Mali HWCPipe PTILES / late-ZS.",
                    kWrapWidth, 12.f);
                contentH += 64.f;
            }

            // ---- Frame --------------------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("frm_frame", "Frame", true))
            {
                StatRow(ui, "f_res", "Render resolution",
                        Format("%ux%u", options.width, options.height));
                StatRow(ui, "f_idx", "Frame index",
                        Format("%u of %u in flight",
                               renderer.GetCurrentFrameIndex(),
                               renderer.GetFrameCount()));
                contentH += 2 * 24.f;
            }

            ui.EndScrollView();
            mLastFrameContentH = contentH + 24.f;
        }
        ui.EndWindow();
    }

    void DebugOverlay::drawSettingsWindow(fra::Renderer&     renderer,
                                          fra::WindowOptions& options,
                                          fra::LightService* lights)
    {
        auto& ui = mUi;

        // Tall enough to show the first sections without scrolling.
        const float winH = std::clamp(ui.LogicalSize().y - 24.f, 320.f, 900.f);

        fra::UiWindowOpts winOpts {};
        winOpts.defaultPos  = { 12.f, 12.f };
        winOpts.defaultSize = { kWindowW, winH };
        winOpts.closable    = false;

        const glm::vec2 sliderSize { kContentW, kSliderH };

        float contentH = 0.f;
        if (ui.BeginWindow("freya_debug", "Freya Settings  (F1 hide)",
                           { kWindowW, winH }, winOpts))
        {
            ui.BeginScrollView("freya_debug_scroll",
                               { kWindowW - 16.f, winH - 64.f },
                               mLastSettingsContentH);

            // ---- Quality ------------------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("dbg_quality", "Quality", true))
            {
                int shadow = static_cast<int>(renderer.GetShadowQuality());
                if (QualityCombo(ui, "Shadow", &shadow))
                    renderer.SetShadowQuality(
                        static_cast<fra::ShadowQuality>(shadow));

                int ssao = static_cast<int>(renderer.GetSsaoQuality());
                if (QualityCombo(ui, "SSAO", &ssao))
                    renderer.SetSsaoQuality(
                        static_cast<fra::SsaoQuality>(ssao));

                int bloom = static_cast<int>(renderer.GetBloomQuality());
                if (QualityCombo(ui, "Bloom", &bloom))
                    renderer.SetBloomQuality(
                        static_cast<fra::BloomQuality>(bloom));

                bool fxaa = renderer.IsFxaaEnabled();
                if (ui.Checkbox("FXAA", &fxaa))
                    renderer.SetFxaaEnabled(fxaa);

                int autoExposure = renderer.IsAutoExposureEnabled() ? 1 : 0;
                ui.Label("Auto exposure", 14.f);
                if (ui.ComboBox(
                        "dbg_auto_exposure",
                        std::span<const std::string_view>(kAutoExposureItems),
                        &autoExposure, { kContentW, 30.f }))
                {
                    renderer.SetAutoExposure(autoExposure == 1);
                }

                int fog = renderer.IsFogEnabled() ? 1 : 0;
                ui.Label("Fog", 14.f);
                if (ui.ComboBox("dbg_fog",
                                std::span<const std::string_view>(kFogItems),
                                &fog, { kContentW, 30.f }))
                {
                    renderer.SetFog(fog == 1);
                }

                int volumetric = renderer.IsVolumetricFogEnabled() ? 1 : 0;
                ui.Label("Volumetric fog", 14.f);
                if (ui.ComboBox("dbg_volumetric_fog",
                                std::span<const std::string_view>(kFogItems),
                                &volumetric, { kContentW, 30.f }))
                {
                    renderer.SetVolumetricFog(volumetric == 1);
                }

                int ssr = renderer.IsSsrEnabled() ? 1 : 0;
                ui.Label("Screen-space reflections", 14.f);
                if (ui.ComboBox("dbg_ssr",
                                std::span<const std::string_view>(kFogItems),
                                &ssr, { kContentW, 30.f }))
                {
                    renderer.SetSsr(ssr == 1);
                }

                int backend = 0;
                for (int i = 0; i < static_cast<int>(kBackendKinds.size()); ++i)
                {
                    if (kBackendKinds[i] == renderer.GetUpscaler())
                        backend = i;
                }
                if (BackendCombo(ui, renderer, &backend))
                    renderer.SetUpscaler(kBackendKinds[backend]);

                int upscaleQuality =
                    static_cast<int>(renderer.GetUpscalerQuality());
                if (UpscaleQualityCombo(ui, &upscaleQuality))
                    renderer.SetUpscalerQuality(
                        static_cast<fra::UpscalerQuality>(upscaleQuality));

                float sharpness = renderer.GetSharpness();
                if (ui.SliderFloat("Sharpness", &sharpness, 0.f, 1.f,
                                   sliderSize))
                    renderer.SetSharpness(sharpness);

                // Defer SetVSync: rebuilding the swapchain mid-frame (open
                // CB / stale image index / new framebuffer count) aborts.
                bool vsync =
                    mPendingVSync ? mPendingVSyncValue : renderer.GetVSync();
                if (ui.Checkbox("VSync", &vsync))
                {
                    mPendingVSync      = true;
                    mPendingVSyncValue = vsync;
                }
                contentH += 9 * 58.f + 2 * kRowH + kSliderRowH;
            }

            // ---- Rendering ----------------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("dbg_render", "Rendering", true))
            {
                float drawDistance = renderer.GetDrawDistance();
                if (ui.SliderFloat("Draw distance", &drawDistance, 50.f, 5000.f,
                                   sliderSize))
                    renderer.SetDrawDistance(drawDistance);

                float ambient = options.ambientIntensity;
                if (ui.SliderFloat("Ambient intensity", &ambient, 0.f, 0.5f,
                                   sliderSize))
                {
                    options.ambientIntensity = ambient;
                    renderer.SetAmbient(options.ambientColor, ambient);
                }
                contentH += 2 * kSliderRowH;

                ui.Label("Ambient color", 14.f);
                glm::vec3 ambientColor = options.ambientColor;
                if (ui.ColorEdit("dbg_ambient_color", &ambientColor))
                {
                    options.ambientColor = ambientColor;
                    renderer.SetAmbient(ambientColor, options.ambientIntensity);
                }
                contentH += kRowH + 3 * kSliderRowH / 2;

                if (lights != nullptr)
                {
                    float exposure = lights->GetExposure();
                    if (ui.SliderFloat("Exposure", &exposure, 0.f, 4.f,
                                       sliderSize))
                        lights->SetExposure(exposure);

                    float ibl = lights->GetIblIntensity();
                    if (ui.SliderFloat("IBL intensity", &ibl, 0.f, 2.f,
                                       sliderSize))
                        lights->SetIblIntensity(ibl);
                    contentH += 2 * kSliderRowH;
                }

                // SSAO tuning sits next to the SSAO quality preset (Quality).
                ui.SliderFloat("SSAO radius", &options.ssaoRadius, 0.05f, 2.0f,
                               sliderSize);
                renderer.SetSsaoRadius(options.ssaoRadius);
                ui.SliderFloat("SSAO bias", &options.ssaoBias, 0.0f, 0.1f,
                               sliderSize);
                renderer.SetSsaoBias(options.ssaoBias);
                ui.SliderFloat("SSAO power", &options.ssaoPower, 0.5f, 4.0f,
                               sliderSize);
                renderer.SetSsaoPower(options.ssaoPower);
                ui.SliderFloat("SSAO intensity", &options.ssaoIntensity, 0.0f,
                               2.0f, sliderSize);
                renderer.SetSsaoIntensity(options.ssaoIntensity);
                contentH += 4 * kSliderRowH;
            }

            // ---- Post-processing ----------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("dbg_post", "Post-processing", true))
            {
                // Bloom and motion blur knobs are read from WindowOptions
                // every frame, so writing the options is enough.
                ui.SliderFloat("Bloom threshold", &options.bloomThreshold, 0.f,
                               3.f, sliderSize);
                ui.SliderFloat("Bloom extract scale",
                               &options.bloomExtractScale, 0.f, 4.f,
                               sliderSize);
                ui.SliderFloat("Bloom strength", &options.bloomStrength, 0.f,
                               2.f, sliderSize);
                contentH += 3 * kSliderRowH;

                bool motionBlur =
                    HasFlag(options.renderFlags, fra::RenderFlags::MotionBlur);
                if (ui.Checkbox("Motion blur", &motionBlur))
                {
                    SetFlag(options.renderFlags, fra::RenderFlags::MotionBlur,
                            motionBlur);
                    // The pass is built in the stage's Rebuild, not per frame.
                    mPendingRebuild = true;
                }
                contentH += kRowH;

                if (motionBlur)
                {
                    ui.SliderFloat("Blur shutter", &options.motionBlurShutter,
                                   0.f, 1.f, sliderSize);
                    ui.SliderFloat("Blur max pixels",
                                   &options.motionBlurMaxPixels, 1.f, 64.f,
                                   sliderSize);
                    contentH += 2 * kSliderRowH;
                }
            }

            // ---- Animation ----------------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("dbg_anim", "Animation", true))
            {
                bool animLod = HasFlag(options.animFlags, fra::AnimFlags::Lod);
                if (ui.Checkbox("Animation LOD", &animLod))
                    SetFlag(options.animFlags, fra::AnimFlags::Lod, animLod);
                ui.TextWrapped(
                    "Read by apps that schedule skinning with "
                    "fra::UpdateAnimLodTier / ConsumeAnimLodTick (SkinnedFox). "
                    "Quantized joints are set at startup.",
                    kWrapWidth, 12.f);
                contentH += kRowH + 48.f;
            }

            // ---- Lights -------------------------------------------------
            if (lights != nullptr)
            {
                contentH += kHeaderH;
                if (ui.CollapsingHeader("dbg_lights", "Lights", true))
                {
                    auto typeToggle =
                        [&](const char* label, fra::LightType type) {
                            bool on = HasFlag(lights->GetLightTypeFlags(type),
                                              fra::LightFlags::Enabled);
                            if (ui.Checkbox(label, &on))
                            {
                                auto flags = lights->GetLightTypeFlags(type);
                                SetFlag(flags, fra::LightFlags::Enabled, on);
                                lights->SetLightTypeFlags(type, flags);
                            }
                        };
                    typeToggle("Directional", fra::LightType::Directional);
                    typeToggle("Point", fra::LightType::Point);
                    typeToggle("Spot", fra::LightType::Spot);
                    typeToggle("Area", fra::LightType::Area);
                    ui.TextWrapped(
                        "Mutes lighting and shadow casting for the type; "
                        "host light data is unchanged.",
                        kWrapWidth, 12.f);
                    contentH += 4 * kRowH + 64.f;
                }
            }

            // ---- Debug views --------------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("dbg_views", "Debug views", true))
            {
                int view = static_cast<int>(renderer.GetDeferredDebugView());
                ui.Label("Deferred view", 14.f);
                if (ui.ComboBox("dbg_deferred_view",
                                std::span<const std::string_view>(kDebugViews),
                                &view, { kContentW, 30.f }))
                {
                    renderer.SetDeferredDebugView(
                        static_cast<fra::DeferredDebugView>(view));
                }

                bool dbgDraw = renderer.IsDebugDrawEnabled();
                if (ui.Checkbox("Debug draw", &dbgDraw))
                    renderer.SetDebugDrawEnabled(dbgDraw);
                contentH += 58.f + kRowH;
            }

            // ---- GPU Cull -----------------------------------------------
            contentH += kHeaderH;
            if (ui.CollapsingHeader("dbg_cull", "GPU Cull", false))
            {
                if (ui.Button("Dump cull frame", { kContentW, 32.f }))
                {
                    fra::Advanced(renderer).RequestCullFrameDump();
                    mCullDumpPending = true;
                    mLastCullDumpPath.clear();
                }
                contentH += 40.f;
                if (mCullDumpPending)
                {
                    ui.Label("Waiting for GPU readback...", 13.f);
                    contentH += 24.f;
                }
                else if (!mLastCullDumpPath.empty())
                {
                    ui.TextWrapped("Wrote " + mLastCullDumpPath, kWrapWidth,
                                   12.f);
                    contentH += 48.f;
                }
                ui.TextWrapped(
                    "Writes frame.json (+ hiz.r32f) under ./cull_dumps/ for "
                    "FreyaGpuTests fixtures.",
                    kWrapWidth, 12.f);
                ui.Separator();
                if (ui.Checkbox("Show cull AABBs", &mShowCullAabbs))
                {
                    if (mShowCullAabbs)
                        renderer.SetDebugDrawEnabled(true);
                }
                ui.TextWrapped(
                    "Wireframe of the AABB the GPU cull compute shader tests "
                    "per instance (mesh-local aabbMin/aabbMax x model). "
                    "Color coding is example-defined.",
                    kWrapWidth, 12.f);
                contentH += 64.f + 12.f + kRowH + 96.f;
            }

            ui.EndScrollView();
            mLastSettingsContentH = contentH + 24.f;
        }
        ui.EndWindow();
    }

    void DebugOverlay::pollCullFrameDump(fra::Renderer& renderer)
    {
        if (!mCullDumpPending)
            return;

        fra::CullFrameSnapshot snap {};
        if (!fra::Advanced(renderer).TryConsumeCullFrameDump(snap))
            return;

        snap.example = mCullDumpExample;
        if (snap.label.empty())
            snap.label = "dump";

        const auto dir  = MakeCullDumpDirectory();
        const auto path = WriteCullFrameDump(snap, dir);
        if (path.empty())
            std::fprintf(stderr, "DebugOverlay: cull dump write failed\n");
        else
            mLastCullDumpPath = path;
        mCullDumpPending = false;
    }

    void DebugOverlay::EndFrame(fra::Renderer& renderer)
    {
        renderer.EndFrame();
    }
} // namespace FreyaExamples
