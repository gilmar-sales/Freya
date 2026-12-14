#pragma once

#include <Freya/Freya.hpp>

#include <FreyaExamples/Fog.hpp>

namespace FreyaExamples
{
    /**
     * @brief Opt-in screen-space reflections for the examples.
     *
     * `FREYA_SSR=1` enables RenderFlags::Ssr. Without it nothing changes. The
     * DebugOverlay "Screen-space reflections" combo toggles it at runtime.
     */
    inline void ConfigureSsr(fra::WindowOptionsBuilder& options)
    {
        if (detail::IsEnabled("FREYA_SSR"))
            options.SetEnableSsr(true);
    }
} // namespace FreyaExamples
