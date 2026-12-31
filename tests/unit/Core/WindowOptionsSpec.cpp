#include <Freya/Builders/EngineOptionsBuilder.hpp>
#include <Freya/WindowOptions.hpp>

#include <gtest/gtest.h>

#include <limits>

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

TEST(WindowOptions, ShadowPresetsControlIndependentBudgets)
{
    using Q = fra::ShadowQuality;
    using F = fra::VsmFilter;
    fra::WindowOptions options;
    EXPECT_EQ(fra::GetVsmSettings(options), fra::ShadowSettingsFor(Q::High));
    options.shadowMinVisibility = .25f;
    const auto check            = [&](Q quality, fra::VsmSettings expected) {
        fra::ApplyShadowQuality(options, quality);
        EXPECT_EQ(fra::GetVsmSettings(options), expected);
        EXPECT_EQ(options.shadowQuality, quality);
        EXPECT_TRUE(
            fra::HasFlag(options.renderFlags, fra::RenderFlags::Shadows));
        EXPECT_EQ(options.shadowMinVisibility, .25f);
    };
    check(Q::Low, { 512, 2.f, 2.f, 6, F::Hard });
    check(Q::Medium, { 1024, 1.5f, 2.f, 24, F::Pcf2x2 });
    check(Q::High, { 2048, 1.f, 2.f, 64, F::Pcf4x4 });
    check(Q::Ultra, { 4096, .75f, 1.5f, 64, F::Pcf4x4 });
    EXPECT_EQ(fra::ShadowSettingsFor(Q::Off).physicalPages, 0u);
}

TEST(WindowOptions, ShadowSwitchPreservesCustomSettingsUntilPresetApplied)
{
    fra::WindowOptions o;
    using Q = fra::ShadowQuality;
    fra::ApplyShadowQuality(o, Q::Medium);
    auto custom          = fra::GetVsmSettings(o);
    custom.maxLocalViews = 0;
    custom.physicalPages = 768;
    fra::ApplyVsmSettings(o, custom);
    fra::ApplyShadowQuality(o, Q::Off);
    EXPECT_EQ(o.shadowQuality, Q::Medium);
    EXPECT_EQ(fra::GetVsmSettings(o), custom);
    fra::SetFlag(o.renderFlags, fra::RenderFlags::Shadows, true);
    EXPECT_EQ(fra::GetVsmSettings(o), custom);
    fra::ApplyShadowQuality(o, Q::Medium);
    EXPECT_EQ(fra::GetVsmSettings(o), fra::ShadowSettingsFor(Q::Medium));
}

TEST(WindowOptions, ShadowSettingsClampAndRejectInvalidScales)
{
    fra::WindowOptions o;
    fra::ApplyVsmSettings(
        o, { 513, -1.f, std::numeric_limits<float>::infinity(), 65,
             static_cast<fra::VsmFilter>(100) });
    EXPECT_EQ(o.vsmPhysicalPages, 512u);
    EXPECT_EQ(o.vsmMaxLocalViews, 64u);
    EXPECT_EQ(o.vsmResolutionScale, 1.f);
    EXPECT_EQ(o.vsmLocalTexelScale, 2.f);
    EXPECT_EQ(o.vsmFilter, fra::VsmFilter::Pcf4x4);
    o.vsmPhysicalPages = 0;
    EXPECT_EQ(fra::GetVsmSettings(o).physicalPages, 64u);
    o.vsmPhysicalPages = 5000;
    EXPECT_EQ(fra::GetVsmSettings(o).physicalPages, 4096u);
}

TEST(EngineOptions, TextureAnisotropyIsClamped)
{
    fra::EngineOptionsBuilder low, high;
    low.SetTextureAnisotropy(0.0f);
    high.SetTextureAnisotropy(64.0f);
    EXPECT_EQ(low.Build()->textureAnisotropy, 1.0f);
    EXPECT_EQ(high.Build()->textureAnisotropy, 16.0f);
}

TEST(WindowOptions, TextureMipBiasIsClamped)
{
    fra::WindowOptionsBuilder builder;
    builder.SetTextureMipBias(-10.0f);
    EXPECT_EQ(builder.Build()->textureMipBias, -4.0f);
}
