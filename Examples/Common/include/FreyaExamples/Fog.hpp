#pragma once

#include <Freya/Freya.hpp>

#include <cstdlib>

namespace FreyaExamples
{
    /**
     * @brief Opt-in analytic height fog for the examples.
     *
     * With the environment variable `FREYA_FOG=1` the renderer enables
     * RenderFlags::Fog with the default FogSettings. Without it, nothing
     * changes. The DebugOverlay "Fog" combo toggles it at runtime.
     */
    inline void ConfigureFog(fra::FreyaOptionsBuilder& options)
    {
        const char* value = std::getenv("FREYA_FOG");
        if (value == nullptr || *value == '\0' || *value == '0')
            return;

        options.SetEnableFog(true);
    }
} // namespace FreyaExamples
