#pragma once

#include "Freya/Export.hpp"

#include "Freya/Config.hpp"

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    class Renderer;

    /**
     * @brief App-facing camera; apply each frame via Apply(Renderer&).
     */
    struct FRA_API Camera
    {
        Vec3  position   = Vec3(0.0f, 0.0f, 3.0f);
        Vec3  target     = Vec3(0.0f);
        Vec3  up         = Vec3(0.0f, 1.0f, 0.0f);
        float fovRadians = Radians(60.0f);
        float nearPlane  = 0.1f;
        float farPlane   = 1000.0f;
        bool  useFov     = true;

        void Apply(Renderer& renderer) const;
    };

} // namespace FREYA_NAMESPACE
