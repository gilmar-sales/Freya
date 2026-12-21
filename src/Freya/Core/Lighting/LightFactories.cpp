#include "Freya/Core/LightService.hpp"

#include <algorithm>
#include <cmath>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    Light MakePointLight(const Vec3& position, const Vec3& color, float radius,
                         float intensity)
    {
        Light light {};
        light.position  = position;
        light.type      = LightType::Point;
        light.color     = color;
        light.radius    = radius;
        light.intensity = intensity;
        return light;
    }

    Light MakeDirectionalLight(const Vec3& direction, const Vec3& color,
                               float intensity)
    {
        Light light {};
        light.type      = LightType::Directional;
        light.color     = color;
        light.direction = Normalize(direction);
        light.intensity = intensity;
        return light;
    }

    Light MakeSpotLight(const Vec3& position, const Vec3& direction,
                        const Vec3& color, float radius, float innerAngleRad,
                        float outerAngleRad, float intensity)
    {
        Light light {};
        light.position    = position;
        light.type        = LightType::Spot;
        light.color       = color;
        light.radius      = radius;
        light.direction   = Normalize(direction);
        light.innerCutoff = std::cos(innerAngleRad);
        light.outerCutoff = std::cos(outerAngleRad);
        light.intensity   = intensity;
        return light;
    }

    Light MakeAreaLight(const Vec3& center, const Vec3& normal,
                        const Vec3& tangent, float halfWidth, float halfHeight,
                        const Vec3& color, float intensity)
    {
        Light light {};
        light.position    = center;
        light.type        = LightType::Area;
        light.color       = color;
        light.direction   = Normalize(normal);
        light.intensity   = intensity;
        light.outerCutoff = std::max(halfWidth, 1e-4f);
        light.halfHeight  = std::max(halfHeight, 1e-4f);

        auto T = tangent - light.direction * Dot(tangent, light.direction);
        if (Dot(T, T) < 1e-8f)
        {
            const Vec3 up = (std::abs(light.direction.y) < 0.99f)
                                ? Vec3(0.0f, 1.0f, 0.0f)
                                : Vec3(1.0f, 0.0f, 0.0f);
            T             = Cross(up, light.direction);
        }
        light.tangent = Normalize(T);
        return light;
    }
} // namespace FREYA_NAMESPACE
