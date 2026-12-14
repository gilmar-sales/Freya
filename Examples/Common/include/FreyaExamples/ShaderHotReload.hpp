#pragma once

#include <Freya/Freya.hpp>

#include <cstdlib>

namespace FreyaExamples
{
    /**
     * @brief Opt-in shader hot reload for the examples.
     *
     * With the environment variable `FREYA_SHADER_HOT_RELOAD=1`, stock
     * shaders are compiled at runtime from the repository's `Shaders/`
     * tree instead of loading the prebuilt `.spv`, and saving any of them
     * (or an `.inc` they include) rebuilds the pipelines in place.
     * Without it, nothing changes.
     */
    inline void ConfigureShaderHotReload(fra::EngineOptionsBuilder& options)
    {
        const char* value = std::getenv("FREYA_SHADER_HOT_RELOAD");
        if (value == nullptr || *value == '\0' || *value == '0')
            return;

        options.SetShaderSourceRoot(FREYA_EXAMPLES_SHADER_SOURCE_DIR)
            .SetShaderHotReload(true);
    }
} // namespace FreyaExamples
