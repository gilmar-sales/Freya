#include <Freya/WindowOptions.hpp>

#include <gtest/gtest.h>

TEST(WindowOptions, ScaledExtentNeverReturnsZeroAxis)
{
    const auto e = fra::ScaledExtent({ 1920, 1080 }, 2);
    EXPECT_EQ(e.width, 960u);
    EXPECT_EQ(e.height, 540u);

    const auto tiny = fra::ScaledExtent({ 1, 1 }, 8);
    EXPECT_EQ(tiny.width, 1u);
    EXPECT_EQ(tiny.height, 1u);

    const auto zeroDiv = fra::ScaledExtent({ 64, 64 }, 0);
    EXPECT_EQ(zeroDiv.width, 64u);
    EXPECT_EQ(zeroDiv.height, 64u);
}

TEST(WindowOptions, ApplyShadowQualityOffDisablesShadows)
{
    fra::WindowOptions o;
    fra::SetFlag(o.renderFlags, fra::RenderFlags::Shadows, true);
    fra::ApplyShadowQuality(o, fra::ShadowQuality::Off);
    EXPECT_FALSE(fra::HasFlag(o.renderFlags, fra::RenderFlags::Shadows));
}

TEST(WindowOptions, ApplyShadowQualityOnEnablesShadowsAndRecordsLevel)
{
    fra::WindowOptions o;
    fra::ApplyShadowQuality(o, fra::ShadowQuality::Ultra);
    EXPECT_TRUE(fra::HasFlag(o.renderFlags, fra::RenderFlags::Shadows));
    EXPECT_EQ(o.shadowQuality, fra::ShadowQuality::Ultra);
}

TEST(WindowOptions, AnimLodTickFiresAtRequestedRate)
{
    float accum = 0.f;
    EXPECT_FALSE(fra::ConsumeAnimLodTick(accum, 0.008f, 30.f));
    EXPECT_TRUE(fra::ConsumeAnimLodTick(accum, 0.03f, 30.f));

    float always = 1.f;
    EXPECT_TRUE(fra::ConsumeAnimLodTick(always, 0.016f, 1e6f));
    EXPECT_FLOAT_EQ(always, 0.f);
}

TEST(WindowOptions, AnimLodHzIgnoresTiersWhenLodDisabled)
{
    fra::WindowOptions o;
    fra::SetFlag(o.animFlags, fra::AnimFlags::Lod, false);
    EXPECT_GE(fra::AnimLodHz(o, 3), 1e5f);
}

TEST(WindowOptions, UpscalerDefaultsToNone)
{
    fra::WindowOptions o;
    EXPECT_EQ(o.upscaler, fra::UpscalerKind::None);
}
