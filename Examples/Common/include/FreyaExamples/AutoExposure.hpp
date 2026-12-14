#pragma once

#include <Freya/Freya.hpp>

#include <cstdlib>

namespace FreyaExamples
{
    /**
     * @brief Opt-in automatic exposure for the examples.
     *
     * With the environment variable `FREYA_AUTO_EXPOSURE=1` the renderer
     * enables RenderFlags::AutoExposure. Without it, nothing changes.
     * Examples that expose the runtime bias keys (F5/F6) call
     * `LightService::SetAutoExposureCompensation` and document them in their
     * help text.
     */
    inline void ConfigureAutoExposure(fra::WindowOptionsBuilder& options)
    {
        const char* value = std::getenv("FREYA_AUTO_EXPOSURE");
        if (value == nullptr || *value == '\0' || *value == '0')
            return;

        options.SetAutoExposure(true);
    }
} // namespace FreyaExamples
