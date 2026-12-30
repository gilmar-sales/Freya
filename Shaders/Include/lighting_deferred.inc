// Shared deferred lighting body. Define FREYA_CEL_LIGHTING before include
// for gbuffer_cell cel banding (PBR.a > 0.5 marks cel, not clearcoat).

#include "Include/light_data.inc"

layout(location = 0) in vec2 inUV;

layout(set = 0, binding = 0) uniform sampler2D inDepth;
layout(set = 0, binding = 1) uniform sampler2D inAlbedo;
layout(set = 0, binding = 2) uniform sampler2D inNormal;
layout(set = 0, binding = 3) uniform sampler2D inPbr;

layout(set = 0, binding = 4) uniform CameraBuffer
{
    mat4 view;
    mat4 projection;
    vec4 ambientLight;
    // Match C++ alignas(64) between ambient and invViewProjection.
    vec4 _pad0;
    vec4 _pad1;
    vec4 _pad2;
    mat4 invViewProjection;
}
camera;

layout(set = 0, binding = 5) uniform LightBuffer
{
    vec4  viewPosition;
    vec4  cameraForward;
    uint  lightCount;       // packed lights in lightData
    uint  globalLightCount; // [0, global): directional + area, never culled
    float iblIntensity;
    float exposure;
    vec4  fogParams; // x density, y heightFalloff, z baseHeight, w distanceStart
    vec4  fogColor;  // rgb in-scatter color, w sunInScatter
    uint  fogEnabled;
    vec4  volumeParams; // x enabled, y near, z far, w slices (froxel volume)
}
lights;

layout(std430, set = 0, binding = 19) readonly buffer LightDataBuffer
{
    GpuLight items[];
}
lightData;

#include "Include/fog.inc"
#include "Include/volumetric.inc"

// Froxel volumetric fog (vol_integrate.comp): rgb accumulated in-scatter,
// a transmittance from the camera to each slice boundary.
layout(set = 0, binding = 28) uniform sampler3D volumetricFroxels;

// Applies the froxel medium to linear, pre-exposure radiance at a surface.
// Sky pixels never reach here.
vec3 ApplyVolumetric(vec3 radiance, vec2 uv, vec3 worldPos)
{
    if (lights.volumeParams.x < 0.5)
        return radiance;
    float depth = dot(worldPos - lights.viewPosition.xyz,
                      lights.cameraForward.xyz);
    float w = VolumeTexcoord(depth, lights.volumeParams.y,
                             lights.volumeParams.z, lights.volumeParams.w);
    vec4 medium = texture(volumetricFroxels, vec3(uv, w));
    return radiance * medium.a + medium.rgb;
}

// Per-tile point/spot lists from light_cull.comp (see light_data.inc).
layout(std430, set = 0, binding = 20) readonly buffer LightTileBuffer
{
    uint data[];
}
lightTiles;

layout(set = 0, binding = 6) uniform sampler2D irradianceMap;
layout(set = 0, binding = 7) uniform samplerCube prefilterMap;
layout(set = 0, binding = 8) uniform sampler2D brdfLUT;
layout(set = 0, binding = 9) uniform sampler2D ltcMatrixMap;
layout(set = 0, binding = 10) uniform sampler2D ltcAmplMap;


layout(set = 0, binding = 15) uniform sampler2D inSsao;
layout(set = 0, binding = 16) uniform sampler2D inVelocity;
layout(set = 0, binding = 17) uniform sampler2D directionalShadowMask;
// Emissive copy of RT3, taken before lighting (Emissive debug view only).
layout(set = 0, binding = 27) uniform sampler2D inEmissive;
// Order-2 SH of the irradiance map: diffuse IBL without a texture fetch.
layout(set = 0, binding = 18) uniform IrradianceShBuffer
{
    vec4 irradianceSh[9];
};

layout(push_constant) uniform LightingPush
{
    uint debugMode;  // DeferredDebugView (0 = lit)
    uint tileCountX; // light tiles per row
    uint reverseZ;   // 1 = Reverse-Z depth
    uint _pad2;
}
push;

layout(location = 0) out vec4 outColor;

vec2 gLightingUV;

// Shadows: virtual shadow maps for every light (see vsm.inc).
#define VSM_SAMPLING
#include "Include/vsm.inc"

layout(std140, set = 0, binding = 21) uniform VsmBuffer
{
    VSM_UNIFORM_BODY
}
vsm;

layout(std430, set = 0, binding = 22) readonly buffer VsmPageTable
{
    uint vsmPages[];
};

layout(set = 0, binding = 23, r32ui) readonly uniform uimage2D vsmPool;
layout(set = 0, binding = 24) uniform usampler2D vsmPoolTex;

layout(std430, set = 0, binding = 25) readonly buffer VsmLevels
{
    VsmLevel vsmLevels[];
};

layout(std430, set = 0, binding = 26) readonly buffer VsmLightViews
{
    uint vsmLightViews[];
};

#include "Include/vsm_lookup.inc"


#define PBR_WITH_SHADOWS
#define FREYA_IBL_SH
#define FREYA_DIRECTIONAL_SHADOW_MASK
#include "Include/ltc.inc"
#include "Include/pbr_ibl.inc"
#include "Include/shadows.inc"
#include "Include/pbr_shade.inc"
#include "Include/gbuffer.inc"

vec3 ReconstructWorldPos(vec2 uv, float depth)
{
    vec4 clip  = vec4(uv * 2.0 - 1.0, depth, 1.0);
    vec4 world = camera.invViewProjection * clip;
    return world.xyz / world.w;
}

// Lights touching this pixel: the global ones (directional, area), then
// the point/spot lights light_cull.comp kept for the pixel's 16x16 tile.
uint gTileBase;

uint LoadLightTile()
{
    gTileBase = LightTileBase(uvec2(gl_FragCoord.xy), push.tileCountX);
    return lights.globalLightCount +
           min(lightTiles.data[gTileBase], kMaxLightsPerTile);
}

uint PixelLightIndex(uint n)
{
    if (n < lights.globalLightCount)
        return n;
    uint k    = n - lights.globalLightCount;
    uint pair = lightTiles.data[gTileBase + 1u + (k >> 1u)];
    return ((k & 1u) == 0u) ? (pair & 0xFFFFu) : (pair >> 16u);
}

vec3 ShadeLight(uint i, vec3 fragPos, vec3 N, vec3 V, vec3 albedo,
                float roughness, float metalness, vec3 F0, bool receiveShadow,
                float coatSpecAtten, bool hasCoat, float coatRoughness,
                float clearcoat)
{
    GpuLight light     = lightData.items[i];
    float    lightType = light.positionType.w;
    vec3     result;
    if (lightType >= 2.5)
    {
        result = calculateAreaLight(
            light.positionType.xyz, light.colorRadius.rgb,
            light.directionInner.xyz, light.tangentRange.xyz,
            light.outerIntensity.x, light.outerIntensity.z,
            light.outerIntensity.y, fragPos, N, V, albedo, roughness,
            metalness, F0, coatSpecAtten);
    }
    else
    {
        result = calculateLight(
            int(i), light.positionType.xyz, lightType, light.colorRadius.rgb,
            light.colorRadius.w, light.tangentRange.w,
            light.directionInner.xyz, light.directionInner.w,
            light.outerIntensity.x, light.outerIntensity.y, fragPos, N, V,
            albedo, roughness, metalness, F0, receiveShadow, coatSpecAtten);
    }
    if (hasCoat)
    {
        result += calculateClearcoatLight(
            light.positionType.xyz, lightType, light.colorRadius.rgb,
            light.colorRadius.w, light.tangentRange.w,
            light.directionInner.xyz, light.directionInner.w,
            light.outerIntensity.x, light.outerIntensity.y, fragPos, N, V,
            coatRoughness, clearcoat);
    }
    return result;
}

// Linearize depth for visualization (works for Reverse-Z and standard).
float VisualizeDepth(float depth, bool reverseZ)
{
    if (reverseZ)
    {
        // Near ≈ 1, far ≈ 0 — flip and compress for readability.
        float t = clamp(1.0 - depth, 0.0, 1.0);
        return pow(t, 0.35);
    }
    return pow(clamp(depth, 0.0, 1.0), 0.35);
}

void main()
{
    gLightingUV    = inUV;
    float depth    = texture(inDepth, inUV).r;
    bool  reverseZ = push.reverseZ != 0u;
    bool  sky      = reverseZ ? (depth <= 1e-6) : (depth >= 0.999999);

    // DeferredDebugView — LDR output, composite skips ACES.
    // SsrRaw (13) takes the lit path: the SSR pass reads the lit scene and then
    // replaces it with the reflection term.
    if (push.debugMode != 0u && push.debugMode != 13u)
    {
        if (sky && push.debugMode != 3u)
        {
            outColor = vec4(1.0, 1.0, 1.0, 0.0);
            return;
        }

        if (push.debugMode == 1u)
        { // Albedo
            outColor = vec4(linearToSrgb(texture(inAlbedo, inUV).rgb), 0.0);
            return;
        }
        if (push.debugMode == 2u)
        { // World normal
            vec3 N   = GBufferUnpackNormal(texture(inNormal, inUV));
            outColor = vec4(N * 0.5 + 0.5, 0.0);
            return;
        }
        if (push.debugMode == 3u)
        { // Depth
            float d  = sky ? 0.0 : VisualizeDepth(depth, reverseZ);
            outColor = vec4(vec3(d), 0.0);
            return;
        }
        if (push.debugMode == 4u)
        { // Roughness
            outColor = vec4(vec3(GBufferUnpackRoughness(texture(inNormal, inUV))), 0.0);
            return;
        }
        if (push.debugMode == 5u)
        { // Metalness
            outColor = vec4(vec3(GBufferUnpackMetalness(texture(inPbr, inUV).rg)), 0.0);
            return;
        }
        if (push.debugMode == 6u)
        { // Material AO (PBR.b when uncoated)
            vec4  nrm = texture(inNormal, inUV);
            float ao  = (GBufferUnpackVariant(nrm) == kGBufferVariantCoat)
                            ? 1.0
                            : GBufferUnpackAo(texture(inPbr, inUV).rg);
            outColor  = vec4(vec3(ao), 0.0);
            return;
        }
        if (push.debugMode == 7u)
        { // Material ID (albedo.a)
            outColor = vec4(vec3(texture(inAlbedo, inUV).a), 0.0);
            return;
        }
        if (push.debugMode == 8u)
        { // Velocity → R=G, G=B scaled
            vec2 vel = texture(inVelocity, inUV).rg;
            outColor = vec4(vel * 10.0 + 0.5, 0.5, 0.0);
            return;
        }
        if (push.debugMode == 9u || push.debugMode == 10u)
        { // SSAO
            float ssao = texture(inSsao, inUV).r;
            float ao   = sky ? 1.0 : ssao;
            outColor   = vec4(vec3(ao), 0.0);
            return;
        }
        if (push.debugMode == 12u)
        { // Emissive (authored value, undoing the kEmissiveIntensity gain)
            vec3 emissive = texture(inEmissive, inUV).rgb / kEmissiveIntensity;
            outColor      = vec4(linearToSrgb(clamp(emissive, 0.0, 1.0)), 0.0);
            return;
        }
        if (push.debugMode == 11u)
        { // Shadows
            vec3  fragPos = ReconstructWorldPos(inUV, depth);
            vec4  nrm     = texture(inNormal, inUV);
            vec3  N       = GBufferUnpackNormal(nrm);
            uint  flags   = GBufferUnpackFlags(nrm);
            bool  receiveShadow = (flags == kGBufferFlagReceiveShadow);
            float minShadow     = 1.0;
            uint lightTotal = LoadLightTile();
            for (uint n = 0u; n < lightTotal; ++n)
            {
                uint     i     = PixelLightIndex(n);
                GpuLight light = lightData.items[i];
                float    lightType = light.positionType.w;
                if (lightType >= 2.5)
                    continue;
                vec3 L;
                if (lightType >= 0.5 && lightType < 1.5)
                    L = normalize(-light.directionInner.xyz);
                else
                    L = normalize(light.positionType.xyz - fragPos);
                float s = GetShadowFactor(int(i), lightType, fragPos, N, L,
                                          receiveShadow);
                minShadow = min(minShadow, s);
            }
            outColor = vec4(vec3(minShadow), 0.0);
            return;
        }
        outColor = vec4(1.0, 0.0, 1.0, 0.0);
        return;
    }

    if (sky)
    {
        discard;
    }

    float ssao = texture(inSsao, inUV).r;

    vec4 albedoSample = texture(inAlbedo, inUV);
    vec4 normalSample = texture(inNormal, inUV);
    vec2 pbrSample    = texture(inPbr, inUV).rg;

    uint flags = GBufferUnpackFlags(normalSample);
    if (flags == kGBufferFlagUnlit)
    {
        discard;
    }

    vec3 fragPos = ReconstructWorldPos(inUV, depth);
    // The sRGB G-buffer performs the RGB decode during sampling.
    vec3  albedo    = albedoSample.rgb;
    float roughness = max(GBufferUnpackRoughness(normalSample), kMinRoughness);
    float metalness = GBufferUnpackMetalness(pbrSample);
    uint  variant   = GBufferUnpackVariant(normalSample);
#ifdef FREYA_CEL_LIGHTING
    // gbuffer_cell marks cel pixels with the cel variant (not clearcoat).
    bool  applyCel  = (variant == kGBufferVariantCel);
    float clearcoat = (variant == kGBufferVariantCoat)
                          ? GBufferUnpackClearcoat(pbrSample)
                          : 0.0;
#else
    float clearcoat = (variant == kGBufferVariantCoat)
                          ? GBufferUnpackClearcoat(pbrSample)
                          : 0.0;
#endif
    // G channel is coat roughness when coated, else material AO.
    float coatRoughness = kMinRoughness;
    float ao;
    if (clearcoat > 1e-3)
    {
        coatRoughness = max(GBufferUnpackCoatRoughness(pbrSample), kMinRoughness);
        ao            = ssao;
    }
    else
    {
        ao = min(GBufferUnpackAo(pbrSample), ssao);
    }

    vec3 N  = GBufferUnpackNormal(normalSample);
    vec3 V  = normalize(lights.viewPosition.xyz - fragPos);
    vec3 F0 = mix(kDielectricF0, albedo, metalness);

    float NdotV = max(dot(N, V), 0.0);
    vec3  Fc    = fresnelSchlick(NdotV, kDielectricF0);
    float coatSpecAtten =
        (clearcoat < 1e-3) ? 1.0
                           : (1.0 - clearcoat * max(Fc.r, max(Fc.g, Fc.b)));

    bool receiveShadow = (flags == kGBufferFlagReceiveShadow);
    vec3 totalLighting =
        calculateIBL(N, V, albedo, roughness, metalness, F0, coatSpecAtten) *
        ao;
    totalLighting += calculateClearcoatIBL(N, V, coatRoughness, clearcoat) * ao;
    // Constant ambient fill (Renderer::SetAmbient): color * intensity * albedo.
    totalLighting += camera.ambientLight.rgb * camera.ambientLight.a *
                     albedo * ao;

    bool hasCoat    = clearcoat > 1e-3;
    uint lightTotal = LoadLightTile();
    for (uint n = 0u; n < lightTotal; ++n)
    {
        totalLighting += ShadeLight(PixelLightIndex(n), fragPos, N, V,
                                    albedo, roughness, metalness, F0,
                                    receiveShadow, coatSpecAtten, hasCoat,
                                    coatRoughness, clearcoat);
    }

    // Radiance is fogged before exposure so the fog color is in scene units.
    vec3 radiance = totalLighting;
#ifdef FREYA_CEL_LIGHTING
    if (applyCel)
    {
        const float kBands      = 4.0;
        const float kShadowLift = 0.22;
        vec3        lumaW       = vec3(0.2126, 0.7152, 0.0722);
        float       luma        = max(dot(totalLighting, lumaW), 0.0);
        float       albedoLuma  = max(dot(albedo, lumaW), 1e-4);
        float       light       = luma / albedoLuma;
        float       soft        = light * (1.0 - kShadowLift) + kShadowLift;
        float       cel         = floor(soft * kBands + 1e-4) / kBands;
        radiance                = albedo * cel;
    }
#endif
    radiance = ApplyFog(max(radiance, vec3(0.0)), fragPos, lights.viewPosition.xyz);
    radiance = ApplyVolumetric(radiance, inUV, fragPos);
    outColor = vec4(
        clamp(radiance * lights.exposure, 0.0, kMaxHdrRadiance), 0.0);
}
