#include <Freya/Core/LightService.hpp>

#include <Freya/Math/Math.hpp>
int main()
{
    const fra::Light light =
        fra::MakePointLight(fra::Vec3(0.0f), fra::Vec3(1.0f), 5.0f);
    return fra::EffectiveLightRange(light) > 0.0f ? 0 : 1;
}
