#ifndef SHADOWS_INC
#define SHADOWS_INC

// Shadow factor of light `i` (an index into lightData) at a receiver. Every
// shadowed light is sampled from its virtual shadow map: the sun through
// its clipmap levels, spot / point lights through their local views.
// Requires light_data.inc, vsm.inc and vsm_lookup.inc (VSM_SAMPLING) with
// their bindings.

float GetShadowFactor(int i, float lightType, vec3 worldPos, vec3 N, vec3 L,
                      bool receiveShadow)
{
    if (!receiveShadow || lightData.items[i].outerIntensity.w < 0.5)
        return 1.0;
    vec3 dir = normalize(L);
    if (dot(N, dir) <= 0.0)
        return 1.0;

    uint  id     = uint(lightData.items[i].idPad.x);
    float shadow = 1.0;
    if (lightType >= 0.5 && lightType < 1.5)
    {
        // Only the directional light the clipmaps were rendered for.
        if (id == vsm.info.z)
            shadow = SampleVsmShadow(worldPos, N, dir);
    }
    else if (lightType < 2.5)
    {
        uint view = VsmLocalView(id, lightType,
                                 lightData.items[i].positionType.xyz,
                                 worldPos);
        if (view < kVsmMaxLocalViews)
            shadow = SampleVsmLocalShadow(view, worldPos, N, dir);
    }
    return mix(vsm.bias.w, 1.0, shadow);
}

#endif
