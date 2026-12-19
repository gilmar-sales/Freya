#pragma once

#include "Freya/WindowOptions.hpp"

#include <vector>

namespace FREYA_NAMESPACE
{
    /// Stop at 1x1 even on small model previews and narrow render targets.
    inline std::vector<Extent2D> BloomPyramidExtents(
        Extent2D full, const WindowOptions& options)
    {
        const auto            quality = options.bloomQuality;
        const auto            count   = quality == BloomQuality::Low      ? 4u
                                        : quality == BloomQuality::Medium ? 5u
                                                                          : 6u;
        std::vector<Extent2D> levels;
        levels.reserve(count);
        auto size = ScaledExtent(full, options.bloomResolutionDivisor);
        for (auto i = 0u; i < count; ++i)
        {
            levels.push_back(size);
            if (size.width == 1 && size.height == 1)
                break;
            size = ScaledExtent(size, 2);
        }
        return levels;
    }
} // namespace FREYA_NAMESPACE
