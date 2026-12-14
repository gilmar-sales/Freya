#include "Freya/Core/Platform/WindowConfigContext.hpp"
#include "Freya/EngineOptions.hpp"
#include <Freya/Builders/WindowOptionsBuilder.hpp>
#include <Freya/WindowOptions.hpp>

#include <gtest/gtest.h>

TEST(WindowConfigContext, FreyaOptionsCopySeedsIndependentContext)
{
    fra::EngineOptions defaults;
    defaults.windowDefaults         = skr::MakeArc<fra::WindowOptions>();
    defaults.windowDefaults->title  = "Main";
    defaults.windowDefaults->width  = 1920;
    defaults.windowDefaults->height = 1080;
    fra::SetFlag(defaults.windowDefaults->windowFlags, fra::WindowFlags::VSync, true);
    defaults.windowDefaults->frameCount = 3;

    fra::WindowConfigContext mainCtx;
    mainCtx.options = defaults.windowDefaults;

    EXPECT_EQ(mainCtx.options->title, "Main");
    EXPECT_EQ(mainCtx.options.get(), defaults.windowDefaults.get());

    fra::WindowOptionsBuilder secondaryBuilder;
    *secondaryBuilder.Build() = *defaults.windowDefaults;
    secondaryBuilder.SetTitle("Game View")
        .SetWidth(1280)
        .SetHeight(720)
        .SetVSync(false);

    fra::WindowConfigContext secondaryCtx;
    secondaryCtx.options = secondaryBuilder.Build();

    EXPECT_NE(secondaryCtx.options.get(), defaults.windowDefaults.get());
    EXPECT_EQ(secondaryCtx.options->title, "Game View");
    EXPECT_EQ(secondaryCtx.options->width, 1280u);
    EXPECT_EQ(secondaryCtx.options->height, 720u);
    EXPECT_FALSE(fra::HasFlag(secondaryCtx.options->windowFlags,
                              fra::WindowFlags::VSync));

    // Template / main options remain unchanged by the secondary clone.
    EXPECT_EQ(defaults.windowDefaults->title, "Main");
    EXPECT_EQ(defaults.windowDefaults->width, 1920u);
    EXPECT_TRUE(
        fra::HasFlag(defaults.windowDefaults->windowFlags, fra::WindowFlags::VSync));
    EXPECT_EQ(defaults.windowDefaults->frameCount, 3u);

    // Shared template mutation is visible through the main context seed.
    defaults.windowDefaults->frameCount = 4;
    EXPECT_EQ(mainCtx.options->frameCount, 4u);
    EXPECT_EQ(secondaryCtx.options->frameCount, 3u);
}

TEST(WindowConfigContext, StartsUnseeded)
{
    fra::WindowConfigContext ctx;
    EXPECT_EQ(ctx.options, nullptr);
}
