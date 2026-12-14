#include "Freya/Core/Gpu/GpuAnimCacheLayout.hpp"

#include <limits>

namespace FREYA_NAMESPACE
{
    std::expected<GpuAnimCacheLayout, std::string> ResolveGpuAnimCacheLayout(
        const std::uint32_t clipCapacity, const std::uint64_t bakeBytes,
        const std::uint32_t sampleStride, const std::uint32_t headerStride,
        const std::uint64_t maxStorageRange)
    {
        if (clipCapacity == 0 || clipCapacity > kGpuAnimMaxClipCapacity)
            return std::unexpected("gpuAnimClipCapacity must be in [1, " +
                                   std::to_string(kGpuAnimMaxClipCapacity) +
                                   "], got " + std::to_string(clipCapacity));
        if (sampleStride == 0 || headerStride == 0)
            return std::unexpected("GPU anim strides must be non-zero");
        if (bakeBytes < sampleStride)
            return std::unexpected(
                "gpuAnimBakeBytes (" + std::to_string(bakeBytes) +
                ") holds no joint sample of " + std::to_string(sampleStride) +
                " bytes");

        // Partial trailing bytes are unused; the pool keeps whole samples.
        const auto samples = bakeBytes / sampleStride;
        if (samples > std::numeric_limits<std::uint32_t>::max())
            return std::unexpected("gpuAnimBakeBytes yields more than 2^32 "
                                   "joint samples");

        GpuAnimCacheLayout layout {};
        layout.clipCapacity   = clipCapacity;
        layout.sampleCapacity = static_cast<std::uint32_t>(samples);
        layout.sampleStride   = sampleStride;
        layout.sampleBytes    = samples * sampleStride;
        layout.headerBytes =
            static_cast<std::uint64_t>(clipCapacity + 1u) * headerStride;

        if (layout.sampleBytes > maxStorageRange)
            return std::unexpected(
                "gpuAnimBakeBytes (" + std::to_string(layout.sampleBytes) +
                " bytes after rounding) exceeds maxStorageBufferRange (" +
                std::to_string(maxStorageRange) + ")");
        if (layout.headerBytes > maxStorageRange)
            return std::unexpected("gpuAnimClipCapacity headers (" +
                                   std::to_string(layout.headerBytes) +
                                   " bytes) exceed maxStorageBufferRange (" +
                                   std::to_string(maxStorageRange) + ")");
        return layout;
    }

} // namespace FREYA_NAMESPACE
