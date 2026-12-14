#pragma once

#include "Freya/Core/LightService.hpp"
#include "Freya/Core/Passes/VirtualShadowMap.hpp"
#include "Freya/WindowOptions.hpp"

#include <Skirnir/Skirnir.hpp>

#include <glm/glm.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Shadows of every light, through virtual shadow maps.
     *
     * Owns the VirtualShadowMap and picks its lights each frame (the sun
     * plus the spot / point lights closest to the camera). Rendering happens
     * in the VirtualShadow frame stage, after the geometry pass and the
     * light culling.
     */
    class ShadowPass
    {
      public:
        ShadowPass(const skr::Arc<WindowOptions>& freyaOptions,
                   skr::Arc<VirtualShadowMap>
                       virtualShadowMap);

        ShadowPass(const ShadowPass&)            = delete;
        ShadowPass& operator=(const ShadowPass&) = delete;

        /// Takes over another pass's resources (swapchain rebuilds).
        void StealResourcesFrom(ShadowPass& other);

        /// Picks this frame's shadowed lights.
        void Update(const LightService& lights, const glm::vec3& cameraPos);

        [[nodiscard]] const skr::Arc<VirtualShadowMap>& GetVirtualShadowMap()
            const
        {
            return mVsm;
        }

      private:
        skr::Arc<WindowOptions>     mWindowOptions;
        skr::Arc<VirtualShadowMap> mVsm;
    };

} // namespace FREYA_NAMESPACE
