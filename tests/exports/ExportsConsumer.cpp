#include <Freya/Core/LightService.hpp>

#include <glm/vec3.hpp>

int main()
{
    const fra::Light light =
        fra::MakePointLight(glm::vec3(0.0f), glm::vec3(1.0f), 5.0f);
    return fra::EffectiveLightRange(light) > 0.0f ? 0 : 1;
}
