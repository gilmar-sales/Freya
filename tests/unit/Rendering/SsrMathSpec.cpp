#include <gtest/gtest.h>

#include <cstddef>

#include "Freya/Core/Lighting/SsrMath.hpp"

namespace
{
    using fra::SsrConfidence;
    using fra::SsrDistanceFade;
    using fra::SsrEdgeFade;
    using fra::SsrGroupCount;
    using fra::SsrPushConstants;
    using fra::SsrRoughnessFade;
    using fra::SsrSmoothStep;
    using fra::SsrTraceExtent;
} // namespace

// The push block is 32 bytes, with no padding, on both sides of the shader.
TEST(SsrMathSpec, PushConstantsLayoutMatchesShaderBlock)
{
    static_assert(sizeof(SsrPushConstants) == 32);
    EXPECT_EQ(offsetof(SsrPushConstants, maxRoughness), 0u);
    EXPECT_EQ(offsetof(SsrPushConstants, intensity), 12u);
    EXPECT_EQ(offsetof(SsrPushConstants, maxSteps), 16u);
    EXPECT_EQ(offsetof(SsrPushConstants, reverseZ), 20u);
    EXPECT_EQ(offsetof(SsrPushConstants, outWidth), 24u);
    EXPECT_EQ(offsetof(SsrPushConstants, outHeight), 28u);
}

TEST(SsrMathSpec, SmoothStepIsHermiteAndClamped)
{
    EXPECT_FLOAT_EQ(SsrSmoothStep(0.0f, 1.0f, -1.0f), 0.0f);
    EXPECT_FLOAT_EQ(SsrSmoothStep(0.0f, 1.0f, 2.0f), 1.0f);
    EXPECT_FLOAT_EQ(SsrSmoothStep(0.0f, 1.0f, 0.5f), 0.5f);
    // Degenerate range is a step, never a division by zero.
    EXPECT_FLOAT_EQ(SsrSmoothStep(0.5f, 0.5f, 0.25f), 0.0f);
    EXPECT_FLOAT_EQ(SsrSmoothStep(0.5f, 0.5f, 0.75f), 1.0f);
}

TEST(SsrMathSpec, EdgeFadeIsOneInsideAndZeroOnTheBorder)
{
    EXPECT_FLOAT_EQ(SsrEdgeFade({ 0.5f, 0.5f }), 1.0f);
    EXPECT_FLOAT_EQ(SsrEdgeFade({ 0.0f, 0.5f }), 0.0f);
    EXPECT_FLOAT_EQ(SsrEdgeFade({ 0.5f, 1.0f }), 0.0f);
    // Either axis at the border is enough.
    EXPECT_FLOAT_EQ(SsrEdgeFade({ 0.5f, 0.0f }), 0.0f);
    EXPECT_GT(SsrEdgeFade({ 0.04f, 0.5f }), 0.0f);
    EXPECT_LT(SsrEdgeFade({ 0.04f, 0.5f }), 1.0f);
}

TEST(SsrMathSpec, RoughnessFadeHoldsThenFallsToZeroAtMax)
{
    const float maxRoughness = 0.5f;
    EXPECT_FLOAT_EQ(SsrRoughnessFade(0.0f, maxRoughness), 1.0f);
    EXPECT_FLOAT_EQ(SsrRoughnessFade(0.3f, maxRoughness), 1.0f); // 60%
    EXPECT_FLOAT_EQ(SsrRoughnessFade(0.5f, maxRoughness), 0.0f);
    EXPECT_FLOAT_EQ(SsrRoughnessFade(0.9f, maxRoughness), 0.0f);
    const float mid = SsrRoughnessFade(0.4f, maxRoughness);
    EXPECT_GT(mid, 0.0f);
    EXPECT_LT(mid, 1.0f);
    // A zero maximum turns reflections off entirely.
    EXPECT_FLOAT_EQ(SsrRoughnessFade(0.0f, 0.0f), 0.0f);
}

TEST(SsrMathSpec, DistanceFadeHoldsThenFallsToZeroAtMax)
{
    const float maxDistance = 40.0f;
    EXPECT_FLOAT_EQ(SsrDistanceFade(0.0f, maxDistance), 1.0f);
    EXPECT_FLOAT_EQ(SsrDistanceFade(32.0f, maxDistance), 1.0f); // 80%
    EXPECT_FLOAT_EQ(SsrDistanceFade(40.0f, maxDistance), 0.0f);
    EXPECT_FLOAT_EQ(SsrDistanceFade(60.0f, maxDistance), 0.0f);
}

TEST(SsrMathSpec, ConfidenceIsTheClampedProductOfFadesAndIntensity)
{
    SsrPushConstants push;
    push.maxRoughness = 0.5f;
    push.maxDistance  = 40.0f;
    push.intensity    = 1.0f;

    // Centre hit, smooth surface, short ray: full confidence.
    EXPECT_FLOAT_EQ(SsrConfidence({ 0.5f, 0.5f }, 0.05f, 2.0f, push), 1.0f);

    // A miss-like edge hit or a rough surface fades to nothing.
    EXPECT_FLOAT_EQ(SsrConfidence({ 0.0f, 0.5f }, 0.05f, 2.0f, push), 0.0f);
    EXPECT_FLOAT_EQ(SsrConfidence({ 0.5f, 0.5f }, 0.5f, 2.0f, push), 0.0f);
    EXPECT_FLOAT_EQ(SsrConfidence({ 0.5f, 0.5f }, 0.05f, 40.0f, push), 0.0f);

    // Intensity scales, then clamps to one.
    push.intensity = 0.5f;
    EXPECT_FLOAT_EQ(SsrConfidence({ 0.5f, 0.5f }, 0.05f, 2.0f, push), 0.5f);
    push.intensity = 4.0f;
    EXPECT_FLOAT_EQ(SsrConfidence({ 0.5f, 0.5f }, 0.05f, 2.0f, push), 1.0f);
}

TEST(SsrMathSpec, TraceExtentIsHalfRoundedUpOrFull)
{
    auto full = SsrTraceExtent(1920, 1080, false);
    EXPECT_EQ(full.width, 1920u);
    EXPECT_EQ(full.height, 1080u);

    auto half = SsrTraceExtent(1920, 1080, true);
    EXPECT_EQ(half.width, 960u);
    EXPECT_EQ(half.height, 540u);

    // Odd sizes round up so the last column of pixels is still traced.
    auto odd = SsrTraceExtent(1921, 1081, true);
    EXPECT_EQ(odd.width, 961u);
    EXPECT_EQ(odd.height, 541u);

    // Never empty.
    auto tiny = SsrTraceExtent(0, 0, true);
    EXPECT_EQ(tiny.width, 1u);
    EXPECT_EQ(tiny.height, 1u);
}

TEST(SsrMathSpec, GroupCountCoversEveryTexel)
{
    EXPECT_EQ(SsrGroupCount(1), 1u);
    EXPECT_EQ(SsrGroupCount(8), 1u);
    EXPECT_EQ(SsrGroupCount(9), 2u);
    EXPECT_EQ(SsrGroupCount(960), 120u);
    EXPECT_EQ(SsrGroupCount(961), 121u);
}
