#include "Freya/Core/PerformanceWindow.hpp"

#include "Freya/Core/Renderer.hpp"
#include "Freya/Core/UiContext.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <string_view>

namespace FREYA_NAMESPACE
{
    namespace
    {
        constexpr Vec4 kAccent { .32f, .88f, .81f, 1 };
        constexpr Vec4 kMuted { .65f, .74f, .84f, 1 };

        void StyleWindow(UiStyle& style)
        {
            style.Var(UiVar::WindowPadding) = 10;
            style.Var(UiVar::ItemSpacing)   = 5;
            style.Var(UiVar::Rounding)      = 5;
            style.Var(UiVar::FontSize)      = 16;
            style.Var(UiVar::FontSizeSmall) = 16;
            style.Color(UiCol::PanelBg)     = { .048f, .073f, .11f, .96f };
            style.Color(UiCol::HeaderBg)    = { .10f, .16f, .23f, 1 };
            style.Color(UiCol::FrameBg)     = { .09f, .13f, .19f, 1 };
            style.Color(UiCol::Border)      = { .2f, .29f, .38f, 1 };
            style.Color(UiCol::Text)        = { .92f, .96f, 1, 1 };
            style.Color(UiCol::TextOutline) = { 0, 0, 0, 0 };
            for (auto c : { UiCol::ProgressFill, UiCol::CheckMark,
                            UiCol::FocusRing })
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
        void EndScroll(UiContext& ui, float height)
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
    } // namespace

    void PerformanceWindow::Draw(UiContext& ui, Renderer& renderer,
                                 const float frameMs, const float updateMs)
    {
        const UiStyle previousStyle = ui.Style();
        StyleWindow(ui.Style());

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
            metric("FPS", frameMs > 1e-3f
                              ? Format("%.0f", 1000.f / frameMs)
                              : "--");
            ui.NextColumn();
            metric("Frame ms", Format("%.2f", frameMs));
            ui.NextColumn();
            metric("GPU ms", ready ? Format("%.2f", gpu.totalGpuMs) : "--");
            ui.EndColumns();
            const auto size  = ui.LogicalSize();
            const auto scale = ui.Scale();
            const auto info  = Format(
                "%.0f x %.0f     Index %u of %u", size.x * scale,
                size.y * scale, renderer.GetCurrentFrameIndex(),
                renderer.GetFrameCount());
            ui.Label(updateMs < 0.f
                         ? info
                         : Format("Update %.2f ms     ", updateMs) + info,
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

        ui.SetStyle(previousStyle);
    }
} // namespace FREYA_NAMESPACE
