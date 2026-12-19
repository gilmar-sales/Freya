#include "Freya/Builders/WindowOptionsBuilder.hpp"
#include "Freya/Core/Passes/BloomPyramid.hpp"

#include <gtest/gtest.h>

TEST(BloomPyramid, PresetsChangeCostAndKeepArtisticControls)
{
    using fra::BloomQuality;
    auto options =
        fra::WindowOptionsBuilder()
            .SetBloomThreshold(0.f)
            .SetBloomExtractScale(1.4f)
            .SetBloomStrength(0.25f)
            .SetBloomScatter(0.9f)
            .Build();

    fra::ApplyBloomQuality(*options, BloomQuality::Off);
    EXPECT_FALSE(fra::HasFlag(options->renderFlags, fra::RenderFlags::Bloom));

    const auto check = [&](BloomQuality quality, unsigned divisor,
                           unsigned count) {
        fra::ApplyBloomQuality(*options, quality);
        EXPECT_TRUE(
            fra::HasFlag(options->renderFlags, fra::RenderFlags::Bloom));
        EXPECT_EQ(options->bloomQuality, quality);
        const auto levels = fra::BloomPyramidExtents({ 1920, 1080 }, *options);
        ASSERT_EQ(levels.size(), count);
        EXPECT_EQ(levels.front().width, 1920u / divisor);
        EXPECT_EQ(levels.front().height, 1080u / divisor);
        for (unsigned i = 1; i < count; ++i)
        {
            EXPECT_EQ(levels[i].width, levels[i - 1].width / 2);
            EXPECT_EQ(levels[i].height, levels[i - 1].height / 2);
        }
        EXPECT_FLOAT_EQ(options->bloomThreshold, 0.f);
        EXPECT_FLOAT_EQ(options->bloomExtractScale, 1.4f);
        EXPECT_FLOAT_EQ(options->bloomStrength, 0.25f);
        EXPECT_FLOAT_EQ(options->bloomScatter, 0.9f);
    };
    check(BloomQuality::Low, 4, 4);
    check(BloomQuality::Medium, 2, 5);
    check(BloomQuality::High, 2, 6);
    check(BloomQuality::Ultra, 1, 6);
}

TEST(BloomPyramid, StopsAtOnePixelAndPreservesNarrowAxes)
{
    fra::WindowOptions options;
    const auto         narrow = fra::BloomPyramidExtents({ 1, 17 }, options);
    ASSERT_EQ(narrow.size(), 4u);
    EXPECT_EQ(narrow.front().height, 8u);
    for (const auto level : narrow)
        EXPECT_EQ(level.width, 1u);
    EXPECT_EQ(narrow.back().height, 1u);

    const auto tiny = fra::BloomPyramidExtents({ 1, 1 }, options);
    ASSERT_EQ(tiny.size(), 1u);
    EXPECT_EQ(tiny.front().width, 1u);
    EXPECT_EQ(tiny.front().height, 1u);
}

TEST(BloomPyramid, BuilderClampsScatterAndSupportsThresholdFreeBloom)
{
    fra::WindowOptionsBuilder builder;
    builder.SetBloomScatter(1.5f).SetBloomThreshold(-1.f);
    EXPECT_FLOAT_EQ(builder.Build()->bloomScatter, 1.f);
    EXPECT_FLOAT_EQ(builder.Build()->bloomThreshold, 0.f);
    builder.SetBloomScatter(-0.5f);
    EXPECT_FLOAT_EQ(builder.Build()->bloomScatter, 0.f);
}
