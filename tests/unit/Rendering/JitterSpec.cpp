#include <gtest/gtest.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "Freya/Core/Upscale/Jitter.hpp"

namespace
{
    using fra::ApplyJitter;
    using fra::HaltonSequence;
    using fra::JitterPixels;

    glm::vec2 ProjectToNdc(const glm::mat4& projection, const glm::vec3& point)
    {
        const glm::vec4 clip = projection * glm::vec4(point, 1.0f);
        return glm::vec2(clip.x, clip.y) / clip.w;
    }
} // namespace

TEST(JitterSpec, HaltonBase2FirstElements)
{
    EXPECT_FLOAT_EQ(HaltonSequence(1, 2), 0.5f);
    EXPECT_FLOAT_EQ(HaltonSequence(2, 2), 0.25f);
    EXPECT_FLOAT_EQ(HaltonSequence(3, 2), 0.75f);
}

TEST(JitterSpec, HaltonBase3FirstElement)
{
    EXPECT_NEAR(HaltonSequence(1, 3), 1.0f / 3.0f, 1e-6f);
}

TEST(JitterSpec, PhasesStayInsideAPixel)
{
    for (std::uint32_t index = 0; index < 64; ++index)
    {
        const auto jitter = JitterPixels(index, 16);
        EXPECT_GE(jitter.x, -0.5f);
        EXPECT_LT(jitter.x, 0.5f);
        EXPECT_GE(jitter.y, -0.5f);
        EXPECT_LT(jitter.y, 0.5f);
    }
}

TEST(JitterSpec, PhasesRepeatAfterPhaseCount)
{
    const auto a = JitterPixels(3, 8);
    const auto b = JitterPixels(11, 8);
    EXPECT_FLOAT_EQ(a.x, b.x);
    EXPECT_FLOAT_EQ(a.y, b.y);
}

TEST(JitterSpec, ZeroPhaseCountMeansNoJitter)
{
    const auto jitter = JitterPixels(5, 0);
    EXPECT_FLOAT_EQ(jitter.x, 0.0f);
    EXPECT_FLOAT_EQ(jitter.y, 0.0f);
}

TEST(JitterSpec, ApplyJitterShiftsByPixelsInNdc)
{
    const auto projection =
        glm::perspective(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
    const glm::vec2 extent(200.0f, 100.0f);
    const glm::vec3 point(0.0f, 0.0f, -5.0f);

    const glm::vec2 before = ProjectToNdc(projection, point);

    glm::mat4 jittered = projection;
    ApplyJitter(jittered, glm::vec2(1.0f, -0.5f), extent);
    const glm::vec2 after = ProjectToNdc(jittered, point);

    // One pixel is 2 / extent in NDC; the shift is in the jitter direction.
    EXPECT_NEAR(after.x - before.x, 2.0f * 1.0f / 200.0f, 1e-5f);
    EXPECT_NEAR(after.y - before.y, 2.0f * -0.5f / 100.0f, 1e-5f);
}

TEST(JitterSpec, ApplyJitterIgnoresDegenerateExtent)
{
    const auto projection =
        glm::perspective(glm::radians(60.0f), 1.0f, 0.1f, 100.0f);
    glm::mat4 jittered = projection;
    ApplyJitter(jittered, glm::vec2(0.5f, 0.5f), glm::vec2(0.0f, 100.0f));
    EXPECT_EQ(jittered, projection);
}
