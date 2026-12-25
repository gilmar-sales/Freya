#pragma once

#include "Freya/Config.hpp"

#include <cstdint>
#include <string>

namespace FREYA_NAMESPACE
{
    /// Order of execution within a frame. FIFO within each stage.
    enum class ComputeStage : std::uint8_t
    {
        BeforeRendering,
        AfterDepth,
        AfterLighting,
        BeforePostProcess,
        AfterRendering
    };

    struct ComputeShaderDesc
    {
        std::string name;
        std::string
            shader; ///< GLSL or SPIR-V, relative to shaderRoot or absolute
        ComputeStage stage = ComputeStage::BeforeRendering;
    };

    enum class ComputeFormat : std::uint8_t
    {
        R32Float,
        RGBA16Float,
        RGBA32Float,
        RGBA8
    };

    struct ComputeImageDesc
    {
        std::uint32_t width  = 0;
        std::uint32_t height = 0;
        ComputeFormat format = ComputeFormat::RGBA16Float;
    };

    struct ComputeStats
    {
        std::uint64_t pipelinesCreated   = 0;
        std::uint64_t dispatchesRecorded = 0;
    };
} // namespace FREYA_NAMESPACE
