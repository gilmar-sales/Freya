#include "Freya/Math/Math.hpp"
#include <Freya/Core/UiContext.hpp>

#include <benchmark/benchmark.h>

#include <string>
#include <vector>

static void BM_UiLayers(benchmark::State& state)
{
    fra::UiDraw              draw;
    std::vector<fra::UiQuad> snapshot;
    const fra::UiLayer       layers[] = { {}, { .inset = fra::Vec4(3) } };
    for (auto _ : state)
    {
        draw.Clear();
        for (int i = 0; i < state.range(0); ++i)
            draw.Layers({ float(i % 40) * 32, float(i / 40) * 32, 32, 32 },
                        layers);
        draw.Snapshot(snapshot);
        benchmark::DoNotOptimize(snapshot);
    }
    state.SetItemsProcessed(state.iterations() * state.range(0) * 2);
}
BENCHMARK(BM_UiLayers)->Arg(64)->Arg(1024);

static void BM_UiEvents(benchmark::State& state)
{
    fra::EventManager manager;
    fra::UiDraw       draw;
    fra::UiContext    ui(&draw);
    ui.BindEvents(manager);
    ui.SetEventsEnabled(state.range(0) != 0);
    manager.Subscribe<fra::UiInteractionEvent>([](auto& e) {
        benchmark::DoNotOptimize(e.id);
    });
    std::vector<std::string> labels;
    for (int i = 0; i < 128; ++i)
        labels.push_back(std::to_string(i));
    unsigned frame = 0;
    for (auto _ : state)
    {
        draw.Clear();
        ui.SetPointerFramebuffer(5, 5 + 40 * (frame++ % 20));
        ui.Begin(.016f, { 1920, 1080 });
        for (auto& name : labels)
            ui.Button(name, { 220, 32 });
        ui.End();
    }
    ui.UnbindEvents(manager);
    state.SetItemsProcessed(state.iterations() * labels.size());
}
BENCHMARK(BM_UiEvents)->ArgName("enabled")->Arg(0)->Arg(1);
BENCHMARK_MAIN();
