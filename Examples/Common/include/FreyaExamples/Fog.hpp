#pragma once

#include <Freya/Freya.hpp>

#include <cstdlib>

namespace FreyaExamples
{
    namespace detail
    {
        inline bool IsEnabled(const char* name)
        {
            const char* value = std::getenv(name);
            return value != nullptr && *value != '\0' && *value != '0';
        }
    } // namespace detail

    /**
     * @brief Opt-in fog for the examples.
     *
     * `FREYA_FOG=1` enables analytic height fog (RenderFlags::Fog) and
     * `FREYA_VOLUMETRIC_FOG=1` the froxel volumetric fog
     * (RenderFlags::VolumetricFog). Without them nothing changes. The
     * DebugOverlay "Fog" and "Volumetric fog" combos toggle them at runtime.
     */
    inline void ConfigureFog(fra::WindowOptionsBuilder& options)
    {
        if (detail::IsEnabled("FREYA_FOG"))
            options.SetEnableFog(true);
        if (detail::IsEnabled("FREYA_VOLUMETRIC_FOG"))
            options.SetEnableVolumetricFog(true);
    }
} // namespace FreyaExamples
