#include "Freya/Math/Math.hpp"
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

        constexpr std::array<std::string_view, 14> kDebugViews = {
            "Lit",       "Albedo",       "Normal",      "Depth",
            "Roughness", "Metalness",    "Material AO", "Material ID",
            "Velocity",  "SSAO Blurred", "SSAO Raw",    "Shadows",
            "Emissive",  "SSR Raw"
        };

        using fra::UiCol;
        using fra::UiVar;
        constexpr fra::Vec4 kAccent { .32f, .88f, .81f, 1 };
        constexpr fra::Vec4 kMuted { .65f, .74f, .84f, 1 };

        void StyleOverlay(fra::UiStyle& style)
        {
            style.Var(UiVar::WindowPadding)   = 10;
            style.Var(UiVar::ItemSpacing)     = 5;
            style.Var(UiVar::Rounding)        = 5;
            style.Var(UiVar::FontSize)        = 16;
            style.Var(UiVar::FontSizeSmall)   = 16;
            style.Color(UiCol::PanelBg)       = { .048f, .073f, .11f, .96f };
            style.Color(UiCol::HeaderBg)      = { .10f, .16f, .23f, 1 };
            style.Color(UiCol::FrameBg)       = { .09f, .13f, .19f, 1 };
            style.Color(UiCol::Button)        = style.Color(UiCol::FrameBg);
            style.Color(UiCol::ButtonHovered) = { .14f, .34f, .42f, 1 };
            style.Color(UiCol::ButtonActive)  = { .08f, .40f, .42f, 1 };
            style.Color(UiCol::Border)        = { .2f, .29f, .38f, 1 };
            style.Color(UiCol::Text)          = { .92f, .96f, 1, 1 };
            style.Color(UiCol::ListSelected) = style.Color(UiCol::ButtonActive);
            style.Color(UiCol::TextOutline)  = { 0, 0, 0, 0 };
            for (auto c : { UiCol::ProgressFill, UiCol::CheckMark,
                            UiCol::SliderGrab, UiCol::FocusRing })
                style.Color(c) = kAccent;
        }

        template <typename... Args>
        std::string Format(const char* fmt, Args... args)
        {
            char buf[256];
            std::snprintf(buf, sizeof(buf), fmt, args...);
            return buf;
        }

        // The scroll parent is offset by the current wheel position.
        void EndScroll(fra::UiContext& ui, float height)
        {
            const auto content = ui.CurrentParent();
            ui.EndScrollView();
            const auto area = ui.CurrentParent();
            if (content.h > height && ui.GetDraw())
            {
                const float top   = area.y + area.h - height;
                const float scale = height / content.h;
                ui.GetDraw()->Rect(
                    { area.x + area.w - 3, top + (top - content.y) * scale, 3,
                      height * scale },
                    kMuted, 1.5f);
            }
        }

        bool Choice(fra::UiContext& ui, std::string_view label,
                    std::span<const std::string_view> items, int* value)
        {
            const float w        = ui.CurrentParent().w;
            float       widths[] = { w * .39f, w * .61f };
            ui.BeginColumns(label, 2, widths);
            ui.LabelColored(label, kMuted, 16);
            ui.NextColumn();
            bool changed = ui.ComboBox(label, items, value, { widths[1], 26 });
            ui.EndColumns();
            return changed;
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
            return Choice(ui, "Upscaler", items, value);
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
        mUi.SetEventsEnabled(false);
        StyleOverlay(mUi.Style());

        mEvents->Subscribe<fra::KeyReleasedEvent>(
            [this, alive = mAlive](const fra::KeyReleasedEvent& event) {
                if (*alive && mInitialized && event.key == mToggleKey)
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

    void DebugOverlay::Draw(fra::Renderer&      renderer,
                            fra::WindowOptions& options,
                            const float         cpuFrameMs,
                            const float         cpuUpdateMs,
                            fra::LightService*  lights)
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
        const fra::UVec2 fb { std::max(options.width, 1u),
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

    void DebugOverlay::drawFrameWindow(fra::Renderer&            renderer,
                                       const fra::WindowOptions& options,
                                       const float               cpuFrameMs,
                                       const float               cpuUpdateMs)
    {
        auto& ui = mUi;

        constexpr float   width = 316;
        fra::UiWindowOpts opts {};
        opts.defaultPos = { std::max(12.f, ui.LogicalSize().x - width - 12),
                            12 };
        if (ui.BeginWindow("freya_frame", "Performance", { width, 308 }, opts))
        {
            const auto                area = ui.CurrentParent();
            fra::FrameGpuTimingSample gpu {};
            const bool ready = renderer.PollFrameGpuTiming(gpu) && gpu.enabled;
            ui.BeginColumns("metrics", 3, nullptr);
            auto metric = [&](std::string_view name, const std::string& value) {
                ui.LabelColored(name, kMuted, 14);
                ui.LabelColored(value, kAccent, 23);
            };
            metric("FPS", cpuFrameMs > 1e-3f
                              ? Format("%.0f", 1000.f / cpuFrameMs)
                              : "--");
            ui.NextColumn();
            metric("CPU ms", Format("%.2f", cpuFrameMs));
            ui.NextColumn();
            metric("GPU ms", ready ? Format("%.2f", gpu.totalGpuMs) : "--");
            ui.EndColumns();
            ui.Label(Format("Update %.2f ms     %u x %u     Index %u of %u",
                            cpuUpdateMs, options.width, options.height,
                            renderer.GetCurrentFrameIndex(),
                            renderer.GetFrameCount()),
                     15);
            ui.Separator();
            ui.BeginColumns("stage_filter", 2, nullptr);
            ui.LabelColored("GPU stages", kMuted, 16);
            ui.NextColumn();
            ui.Checkbox("Show all", &mShowAllStages, { area.w / 2, 20 });
            ui.EndColumns();
            const auto  filter = ui.LastItemRect();
            const float h =
                std::max(1.f, area.y + area.h - filter.y - filter.h - 5);
            const bool autoExposure = renderer.IsAutoExposureEnabled();
            auto       visible = [&](const fra::FrameGpuStageTiming& stage) {
                // ResetOutput can exceed the timing threshold even when off.
                return mShowAllStages ||
                       (stage.gpuMs >= .005f &&
                        (autoExposure ||
                         std::string_view(stage.name) != "AutoExposure"));
            };
            int rows = 0;
            for (unsigned i = 0; i < gpu.stageCount; ++i)
                rows += visible(gpu.stages[i]);
            if (!ready || !rows)
                ui.LabelColored(ready ? "No stages match the filter"
                                      : "Waiting for GPU timestamps",
                                kMuted, 15);
            else
            {
                ui.BeginScrollView(
                    mShowAllStages ? "all_stages" : "active_stages",
                    { area.w, h }, rows * 21.f);
                for (unsigned i = 0; i < gpu.stageCount; ++i)
                {
                    const auto& stage = gpu.stages[i];
                    if (!visible(stage))
                        continue;
                    float widths[] = { area.w * .49f, area.w * .28f,
                                       area.w * .23f };
                    ui.BeginColumns("stage", 3, widths);
                    ui.Label(stage.name, 16);
                    ui.NextColumn();
                    ui.ProgressBar(
                        std::clamp(
                            stage.gpuMs / std::max(.001f, gpu.totalGpuMs), 0.f,
                            1.f),
                        { widths[1] - 10, 10 });
                    ui.NextColumn();
                    ui.LabelColored(Format("%.2f ms", stage.gpuMs), kMuted, 16);
                    ui.EndColumns();
                }
                EndScroll(ui, h);
            }
        }
        ui.EndWindow();
    }

    void DebugOverlay::drawSettingsWindow(fra::Renderer&      renderer,
                                          fra::WindowOptions& options,
                                          fra::LightService*  lights)
    {
        auto& ui = mUi;

        fra::UiWindowOpts opts {};
        opts.defaultPos  = { 12, 12 };
        const auto title = mToggleKey == fra::KeyCode::F1
                               ? "Freya Settings    /    F1"
                               : "Freya Settings";
        if (ui.BeginWindow("freya_debug", title, { 344, 440 }, opts))
        {
            const auto           area  = ui.CurrentParent();
            constexpr std::array pages = { "Quality", "Scene", "Effects",
                                           "Debug" };
            ui.BeginGrid("pages", 4, { (area.w - 12) / 4, 30 }, 4);
            for (int i = 0; i < 4; ++i)
            {
                const bool active = mPage == i;
                if (active)
                    ui.PushStyleColor(UiCol::Button,
                                      ui.Style().Color(UiCol::ButtonActive));
                if (ui.Button(pages[i]))
                    mPage = i;
                if (active)
                    ui.PopStyleColor();
            }
            ui.EndGrid();
            const float     w = area.w;
            const fra::Vec2 sliderSize { w, 14 };
            const float     viewHeight = std::max(1.f, area.h - 34);
            ui.BeginScrollView(Format("settings_%d", mPage),
                               { w, viewHeight },
                               mPageHeights[mPage]);
            if (mPage == 0)
            {
                ui.LabelColored("Rendering quality", kAccent, 16);
                int shadow = static_cast<int>(renderer.GetShadowQuality());
                if (Choice(ui, "Shadow", kQualityItems, &shadow))
                    renderer.SetShadowQuality(
                        static_cast<fra::ShadowQuality>(shadow));

                const auto stats = renderer.GetVsmStats();
                if (stats.valid &&
                    ui.CollapsingHeader("vsm_stats", "Shadow cache", false))
                {
                    ui.Label(
                        Format("%u / %u pages free   %u MiB", stats.freePages,
                               stats.physicalPages, stats.physicalPages / 16),
                        14);
                    ui.Label(
                        Format("%u dirty   %u requests   %u failed",
                               stats.dirtyPages, stats.requestedAllocations,
                               stats.failedAllocations),
                        14);
                    ui.Label(Format("%u local views   LOD bias %.2f",
                                    stats.activeLocalViews, stats.lodBias),
                             14);
                    ui.Label(Format("Draws %u / %u requested",
                                    stats.emittedDraws, stats.requestedDraws),
                             14);
                }

                int ssao = static_cast<int>(renderer.GetSsaoQuality());
                if (Choice(ui, "SSAO", kQualityItems, &ssao))
                    renderer.SetSsaoQuality(
                        static_cast<fra::SsaoQuality>(ssao));

                int bloom = static_cast<int>(renderer.GetBloomQuality());
                if (Choice(ui, "Bloom", kQualityItems, &bloom))
                    renderer.SetBloomQuality(
                        static_cast<fra::BloomQuality>(bloom));

                ui.BeginGrid("features", 2, { (w - 6) / 2, 22 }, 6);
                bool fxaa = renderer.IsFxaaEnabled();
                if (ui.Checkbox("FXAA", &fxaa))
                    renderer.SetFxaaEnabled(fxaa);
                bool exposure = renderer.IsAutoExposureEnabled();
                if (ui.Checkbox("Auto exposure", &exposure))
                    renderer.SetAutoExposure(exposure);
                bool fog = renderer.IsFogEnabled();
                if (ui.Checkbox("Fog", &fog))
                    renderer.SetFog(fog);
                bool volume = renderer.IsVolumetricFogEnabled();
                if (ui.Checkbox("Volumetric fog", &volume))
                    renderer.SetVolumetricFog(volume);
                bool ssr = renderer.IsSsrEnabled();
                if (ui.Checkbox("Reflections (SSR)", &ssr))
                    renderer.SetSsr(ssr);
                // Defer SetVSync: rebuilding the swapchain mid-frame (open
                // CB / stale image index / new framebuffer count) aborts.
                bool vsync =
                    mPendingVSync ? mPendingVSyncValue : renderer.GetVSync();
                if (ui.Checkbox("VSync", &vsync))
                {
                    mPendingVSync      = true;
                    mPendingVSyncValue = vsync;
                }

                ui.EndGrid();
                ui.Separator();
                ui.LabelColored("Upscaling", kAccent, 16);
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
                if (Choice(ui, "Preset", kUpscaleQualityItems, &upscaleQuality))
                    renderer.SetUpscalerQuality(
                        static_cast<fra::UpscalerQuality>(upscaleQuality));

                float sharpness = renderer.GetSharpness();
                if (ui.SliderFloat("Sharpness", &sharpness, 0.f, 1.f,
                                   sliderSize))
                    renderer.SetSharpness(sharpness);
            }

            if (mPage == 1)
            {
                ui.LabelColored("Environment", kAccent, 16);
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

                if (ui.CollapsingHeader("ambient", "Ambient color", false))
                {
                    fra::Vec3 ambientColor = options.ambientColor;
                    if (ui.ColorEdit("dbg_ambient_color", &ambientColor))
                    {
                        options.ambientColor = ambientColor;
                        renderer.SetAmbient(ambientColor,
                                            options.ambientIntensity);
                    }
                }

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
                }
            }

            // ---- Lights -------------------------------------------------
            if (mPage == 1 && lights != nullptr)
            {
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
                    ui.BeginGrid("light_types", 2, { (w - 6) / 2, 22 }, 6);
                    typeToggle("Directional", fra::LightType::Directional);
                    typeToggle("Point", fra::LightType::Point);
                    typeToggle("Spot", fra::LightType::Spot);
                    typeToggle("Area", fra::LightType::Area);
                    ui.EndGrid();
                    ui.LabelColored("Controls lighting and shadows.", kMuted,
                                    15);
                }
            }

            if (mPage == 2)
            {
                ui.LabelColored("Ambient occlusion", kAccent, 16);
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
                ui.LabelColored("Bloom", kAccent, 16);
                // Bloom and motion blur knobs are read from WindowOptions
                // every frame, so writing the options is enough.
                ui.SliderFloat("Bloom threshold", &options.bloomThreshold, 0.f,
                               3.f, sliderSize);
                ui.SliderFloat("Bloom extract scale",
                               &options.bloomExtractScale, 0.f, 4.f,
                               sliderSize);
                ui.SliderFloat("Bloom scatter", &options.bloomScatter, 0.f, 1.f,
                               sliderSize);
                ui.SliderFloat("Bloom strength", &options.bloomStrength, 0.f,
                               2.f, sliderSize);

                bool motionBlur =
                    HasFlag(options.renderFlags, fra::RenderFlags::MotionBlur);
                if (ui.Checkbox("Motion blur", &motionBlur))
                {
                    SetFlag(options.renderFlags, fra::RenderFlags::MotionBlur,
                            motionBlur);
                    // The pass is built in the stage's Rebuild, not per frame.
                    mPendingRebuild = true;
                }

                if (motionBlur)
                {
                    ui.SliderFloat("Blur shutter", &options.motionBlurShutter,
                                   0.f, 1.f, sliderSize);
                    ui.SliderFloat("Blur max pixels",
                                   &options.motionBlurMaxPixels, 1.f, 64.f,
                                   sliderSize);
                }
            }

            if (mPage == 3)
            {
                // ---- Debug views --------------------------------------------
                ui.LabelColored("Inspection", kAccent, 16);
                int view = static_cast<int>(renderer.GetDeferredDebugView());
                if (Choice(ui, "Deferred view", kDebugViews, &view))
                    renderer.SetDeferredDebugView(
                        static_cast<fra::DeferredDebugView>(view));
                bool dbgDraw = renderer.IsDebugDrawEnabled();
                if (ui.Checkbox("Debug draw", &dbgDraw))
                    renderer.SetDebugDrawEnabled(dbgDraw);
                // ---- Animation ----------------------------------------------
                if (ui.CollapsingHeader("dbg_anim", "Animation", true))
                {
                    bool animLod =
                        HasFlag(options.animFlags, fra::AnimFlags::Lod);
                    if (ui.Checkbox("Animation LOD", &animLod))
                        SetFlag(options.animFlags, fra::AnimFlags::Lod,
                                animLod);
                    ui.LabelColored(
                        "Requires animation LOD support in the app.", kMuted,
                        15);
                }

                // ---- GPU Cull -----------------------------------------------
                if (ui.CollapsingHeader("dbg_cull", "GPU culling", true))
                {
                    if (ui.Button("Dump cull frame", { w, 32.f }))
                    {
                        fra::Advanced(renderer).RequestCullFrameDump();
                        mCullDumpPending = true;
                        mLastCullDumpPath.clear();
                    }
                    if (mCullDumpPending)
                    {
                        ui.Label("Waiting for GPU readback...", 13.f);
                    }
                    else if (!mLastCullDumpPath.empty())
                    {
                        ui.TextWrapped("Wrote " + mLastCullDumpPath, w, 12.f);
                    }
                    ui.LabelColored("Saves frame data to ./cull_dumps/", kMuted,
                                    15);
                    ui.Separator();
                    if (ui.Checkbox("Show cull AABBs", &mShowCullAabbs))
                    {
                        if (mShowCullAabbs)
                            renderer.SetDebugDrawEnabled(true);
                    }
                    ui.LabelColored(
                        "Draws instance bounds used for GPU culling.", kMuted,
                        15);
                }
            }
            const auto last     = ui.LastItemRect();
            mPageHeights[mPage] = last.y + last.h - ui.CurrentParent().y + 5;
            EndScroll(ui, viewHeight);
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
