#ifndef SHADOWS_INC
#define SHADOWS_INC

// Requires UBOs `lights` and `shadows`, the `lightData` SSBO
// (light_data.inc), plus spot/point shadow samplers declared by the
// including shader. The sun uses the virtual shadow map (vsm_lookup.inc). Shadow slots name lights by their stable id
// (idPad.x), not by their packed index.

const vec2 kPoissonDisk[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2(0.94558609, -0.76890725),
    vec2(-0.094184101, -0.92938870), vec2(0.34495938, 0.29387760),
    vec2(-0.91588581, 0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543, 0.27676845), vec2(0.97484398, 0.75648379),
    vec2(0.44323325, -0.97511554), vec2(0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2(0.79197514, 0.19090188),
    vec2(-0.24188840, 0.99706507), vec2(-0.81409955, 0.91437590),
    vec2(0.19984126, 0.78641367), vec2(0.14383161, -0.14100790));

int SoftShadowTapCount() {
    return clamp(int(shadows.pcss.w + 0.5), 1, 16);
}

// Prefer the bound atlas size so spot/point soft radii match their maps.
float SpotMapResolution() {
    return max(float(textureSize(spotShadowMap, 0).x), 1.0);
}

float PointMapResolution() {
    return max(float(textureSize(pointShadowMap, 0).x), 1.0);
}

float SoftUvRadius(float texelWorld, float maxTexels, float mapRes) {
    float ts = max(texelWorld, 1e-6);
    float softTexels =
        clamp(shadows.pcss.x / ts, 1.0, min(shadows.pcss.y, maxTexels));
    return softTexels / max(mapRes, 1.0);
}

void ShadowTangentBasis(vec3 axis, out vec3 T, out vec3 B) {
    vec3 up = abs(axis.y) < 0.99 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    T = normalize(cross(up, axis));
    B = cross(axis, T);
}

float SoftShadow2DUV(sampler2DArrayShadow map, mat4 lightVP, vec3 biased,
                     float layer, float depthBiasAmount, float uvRadius) {
    vec4 centerClip = lightVP * vec4(biased, 1.0);
    vec3 centerNdc = centerClip.xyz / centerClip.w;
    if (abs(centerNdc.x) > 1.0 || abs(centerNdc.y) > 1.0)
        return 1.0;

    vec2 uv = centerNdc.xy * 0.5 + 0.5;
    bool reverseZ = shadows.reverseZ.x > 0.5;
    float depthRef = reverseZ ? (centerNdc.z + depthBiasAmount)
                              : (centerNdc.z - depthBiasAmount);

    int tapCount = SoftShadowTapCount();
    float result = 0.0;
    for (int i = 0; i < 16; ++i) {
        if (i >= tapCount)
            break;
        vec2 sampleUv = uv + kPoissonDisk[i] * uvRadius;
        if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 ||
            sampleUv.y > 1.0) {
            result += 1.0;
            continue;
        }
        result += texture(map, vec4(sampleUv, layer, depthRef));
    }
    return result / float(tapCount);
}

float ShadowDistanceFade(float dist, float far) {
    float fadeStart = max(far * 0.5, far - 8.0);
    return 1.0 - smoothstep(fadeStart, far, dist);
}

float SampleSpotShadow(int lightIndex, vec3 worldPos, vec3 N, vec3 L) {
    int lightId = int(lightData.items[lightIndex].idPad.x);
    int slot = -1;
    for (int s = 0; s < 4; ++s) {
        if (int(shadows.spotLightIndex[s]) == lightId) {
            slot = s;
            break;
        }
    }
    if (slot < 0)
        return 1.0;

    vec3 lightPos = lightData.items[lightIndex].positionType.xyz;
    vec3 aim = normalize(lightData.items[lightIndex].directionInner.xyz);
    float outer = lightData.items[lightIndex].outerIntensity.x;
    vec3 fromLight = worldPos - lightPos;
    float distHint = length(fromLight);
    if (distHint < 1e-5)
        return 1.0;
    if (dot(fromLight / distHint, aim) < outer)
        return 1.0;

    float radius = lightData.items[lightIndex].colorRadius.w;
    float fade = ShadowDistanceFade(distHint, radius);
    if (fade <= 0.0)
        return 1.0;

    float nDotL = max(dot(N, normalize(L)), 0.0);
    float slope = sqrt(max(1.0 - nDotL * nDotL, 0.0));
    float spotRes = SpotMapResolution();
    float texelWorld = (2.0 * distHint) / spotRes;
    float normalScale = texelWorld * shadows.params.y * (0.5 + 1.5 * slope);
    float lightPush = texelWorld * (1.0 + slope);
    vec3 biased = worldPos + N * normalScale + normalize(L) * lightPush;
    float depthBiasAmount = shadows.params.x * (1.0 + 1.5 * slope);

    return mix(1.0,
               SoftShadow2DUV(spotShadowMap, shadows.spotViewProj[slot],
                              biased, float(slot), depthBiasAmount,
                              SoftUvRadius(texelWorld, shadows.pcss.y, spotRes)),
               fade);
}

float SamplePointShadow(int lightIndex, vec3 worldPos, vec3 N) {
    int lightId = int(lightData.items[lightIndex].idPad.x);
    int slot = -1;
    for (int s = 0; s < 2; ++s) {
        if (int(shadows.pointLightIndex[s]) == lightId) {
            slot = s;
            break;
        }
    }
    if (slot < 0)
        return 1.0;

    vec3 lightPos = shadows.pointLightPosFar[slot].xyz;
    float far = shadows.pointLightPosFar[slot].w;

    vec3 toLight = lightPos - worldPos;
    float distToLight = length(toLight);
    if (distToLight < 1e-5 || distToLight >= far)
        return 1.0;

    vec3 L = toLight / distToLight;
    float nDotL = max(dot(N, L), 0.0);
    float slope = sqrt(max(1.0 - nDotL * nDotL, 0.0));
    bool reverseZ = shadows.reverseZ.x > 0.5;
    float pointRes = PointMapResolution();
    float texelWorld = (2.0 * distToLight) / pointRes;
    float normalScale = texelWorld * shadows.params.y * (0.5 + 1.5 * slope);
    float lightPush = texelWorld * (1.0 + slope);
    vec3 biased = worldPos + N * normalScale + L * lightPush;
    vec3 dir = biased - lightPos;
    float dist = length(dir);
    if (dist >= far)
        return 1.0;

    float linear = dist / far;
    float encoded = reverseZ ? (1.0 - linear) : linear;
    float depthBias = shadows.params.x * (1.0 + 1.5 * slope);
    float depthRef = reverseZ ? (encoded + depthBias) : (encoded - depthBias);

    vec3 Ndir = normalize(dir);
    vec3 T, B;
    ShadowTangentBasis(Ndir, T, B);
    // Same world-space penumbra budget as spot/cascade (UV radius ≈ angle
    // for a face-sized projection at this distance).
    float softAngle =
        max(SoftUvRadius(texelWorld, shadows.pcss.y, pointRes), 1.0 / pointRes);
    int tapCount = SoftShadowTapCount();
    float result = 0.0;
    for (int i = 0; i < 16; ++i) {
        if (i >= tapCount)
            break;
        vec2 o = kPoissonDisk[i] * softAngle;
        vec3 sampleDir = normalize(Ndir + T * o.x + B * o.y);
        result += texture(pointShadowMap, vec4(sampleDir, float(slot)),
                          depthRef);
    }
    float fade = ShadowDistanceFade(distToLight, far);
    return mix(1.0, result / float(tapCount), fade);
}

float GetShadowFactor(int i, float lightType, vec3 worldPos, vec3 N,
                      vec3 L, bool receiveShadow) {
    if (!receiveShadow || lightData.items[i].outerIntensity.w < 0.5)
        return 1.0;
    float shadow = 1.0;
    if (lightType >= 0.5 && lightType < 1.5) {
#ifdef VSM_SAMPLING
        // Only the light the virtual shadow map was rendered for.
        shadow = int(lightData.items[i].idPad.x) == int(vsm.info.z)
                     ? SampleVsmShadow(worldPos, N, L)
                     : 1.0;
#endif
    } else if (lightType >= 1.5 && lightType < 2.5) {
        if (max(dot(N, normalize(L)), 0.0) <= 0.0)
            return 1.0;
        shadow = SampleSpotShadow(i, worldPos, N, L);
    } else if (lightType < 0.5) {
        if (max(dot(N, normalize(L)), 0.0) <= 0.0)
            return 1.0;
        shadow = SamplePointShadow(i, worldPos, N);
    }
    return mix(shadows.pcss.z, 1.0, shadow);
}

#endif
