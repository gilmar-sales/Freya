#pragma once

#include <cstdint>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Radical inverse of index in the given base, in [0, 1).
     *
     * Halton sequence element used for sub-pixel jitter.
     */
    [[nodiscard]] inline float HaltonSequence(std::uint32_t index,
                                              std::uint32_t base)
    {
        float fraction = 1.0f;
        float result   = 0.0f;
        while (index > 0)
        {
            fraction /= static_cast<float>(base);
            result += fraction * static_cast<float>(index % base);
            index /= base;
        }
        return result;
    }

    /**
     * @brief Sub-pixel jitter of one phase, in render pixels, in [-0.5, 0.5).
     *
     * Phases cycle through a Halton(2,3) sequence of phaseCount entries. The
     * sequence starts at 1 so phase 0 is not the pixel centre.
     */
    [[nodiscard]] inline glm::vec2 JitterPixels(std::uint32_t index,
                                                std::uint32_t phaseCount)
    {
        if (phaseCount == 0)
            return { 0.0f, 0.0f };
        const std::uint32_t i = (index % phaseCount) + 1;
        return { HaltonSequence(i, 2) - 0.5f, HaltonSequence(i, 3) - 0.5f };
    }

    /**
     * @brief Shifts a perspective projection by a sub-pixel jitter.
     *
     * Adds a term to the third column. For a perspective projection clip w is
     * -z view, so a term d * z in clip x becomes -d after the divide. The
     * sign is compensated here so the rasterized image moves by exactly
     * 2 * jitter / extent in NDC (jitter in pixels). Vulkan NDC has no
     * sign flip on x, so the offset is applied to x and y the same way.
     *
     * @param projection     Projection to modify (column-major glm matrix).
     * @param jitterPixels   Jitter in render pixels.
     * @param renderExtent   Render resolution in pixels.
     */
    inline void ApplyJitter(glm::mat4& projection, glm::vec2 jitterPixels,
                            glm::vec2 renderExtent)
    {
        if (renderExtent.x <= 0.0f || renderExtent.y <= 0.0f)
            return;
        projection[2][0] -= 2.0f * jitterPixels.x / renderExtent.x;
        projection[2][1] -= 2.0f * jitterPixels.y / renderExtent.y;
    }
} // namespace FREYA_NAMESPACE
