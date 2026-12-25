// Shared by the sea, the underwater pass and the buoyancy query, so the three
// agree on where the water is.

#define MAX_HULLS 4
#define GEOMETRY_WAVES 6
#define DETAIL_OCTAVES 6

// Mirror of OceanParams in Main.cpp (scalar layout).
struct Ocean {
    float seaLevel;
    float amplitude;
    float wavelength; // of the longest wave
    float speed;
    vec3  sunDirection; // towards the sun
    float sunIntensity;
    vec3  waterColor;
    vec3  scatterColor;
    vec3  zenithColor;
    vec3  horizonColor;
    vec3  absorption; // per metre, underwater
    float roundness;  // lens bend of the horizon, 0 = flat
    uint  hullCount;
    float hullHalfWidth;
    float hullHalfLength;
    float hullFloor;
    float hullRim;
    mat4  worldToHull[MAX_HULLS];
};

FREYA_PARAMS { Ocean ocean; } p;

// Height (x) and slope along X and Z (yz) of a sum of peaked waves.
vec3 waveSurface(vec2 xz, float time, int waves)
{
    float frequency = 6.2831853 / p.ocean.wavelength;
    float amplitude = p.ocean.amplitude;
    float angle     = 0.6;
    float height    = 0.0;
    vec2  slope     = vec2(0.0);
    vec2  position  = xz;

    for (int i = 0; i < waves; ++i)
    {
        vec2  direction = vec2(cos(angle), sin(angle));
        float phase     = dot(direction, position) * frequency +
                          time * p.ocean.speed * sqrt(9.81 * frequency);
        // exp(sin - 1) gives sharp crests and flat troughs.
        float wave  = exp(sin(phase) - 1.0);
        float dWave = wave * cos(phase) * frequency;

        height += amplitude * (wave - 0.466); // 0.466: mean of exp(sin - 1)
        slope  += amplitude * dWave * direction;
        // Each wave drags the next ones, which breaks up the repetition.
        position -= direction * amplitude * dWave * 0.35;

        amplitude *= 0.78;
        frequency *= 1.23;
        angle += 2.39996; // golden angle
    }
    return vec3(p.ocean.seaLevel + height, slope);
}

float waveHeight(vec2 xz, float time)
{
    return waveSurface(xz, time, GEOMETRY_WAVES).x;
}

vec3 skyColor(vec3 direction)
{
    // Same gradient as Freya's procedural sky.
    float up = max(direction.y, 0.0);
    return mix(p.ocean.horizonColor, p.ocean.zenithColor, pow(up, 0.6));
}

vec2 noiseHash(vec2 cell)
{
    uvec2 q = uvec2(ivec2(cell)) * uvec2(1597334673u, 3812015801u);
    uint  h = (q.x ^ q.y) * 1597334673u;
    return vec2(uvec2(h, h * 48271u) >> 8u) / float(0xffffffu) * 2.0 - 1.0;
}

// Gradient noise in about [-1, 1]: value (x) and derivative (yz).
vec3 noise(vec2 x)
{
    vec2 i  = floor(x);
    vec2 f  = fract(x);
    vec2 u  = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);
    vec2 du = 30.0 * f * f * (f * (f - 2.0) + 1.0);

    vec2  ga = noiseHash(i);
    vec2  gb = noiseHash(i + vec2(1.0, 0.0));
    vec2  gc = noiseHash(i + vec2(0.0, 1.0));
    vec2  gd = noiseHash(i + vec2(1.0, 1.0));
    float a  = dot(ga, f);
    float b  = dot(gb, f - vec2(1.0, 0.0));
    float c  = dot(gc, f - vec2(0.0, 1.0));
    float d  = dot(gd, f - vec2(1.0, 1.0));

    float k = a - b - c + d;
    vec2  derivative =
        ga + u.x * (gb - ga) + u.y * (gc - ga) +
        u.x * u.y * (ga - gb - gc + gd) +
        du * (vec2(u.y, u.x) * k + vec2(b, c) - a);
    return vec3(a + u.x * (b - a) + u.y * (c - a) + u.x * u.y * k, derivative);
}

// Slope (xy) of the chop that is too small for the geometry: ridged noise
// octaves, sharp at the crests. Octaves smaller than a pixel fade out and are
// reported as slope variance (z), which widens the sun glints instead of
// aliasing.
vec3 chopSlope(vec2 xz, float time, float footprint)
{
    const mat2 turn      = mat2(0.80, 0.60, -0.60, 0.80);
    mat2       rotation  = mat2(1.0);
    float      frequency = 2.2 / p.ocean.wavelength * 4.0; // cells per metre
    float      steepness = 0.21;
    vec2       slope     = vec2(0.0);
    float      variance  = 0.0;
    float      angle     = 0.9;

    for (int i = 0; i < DETAIL_OCTAVES; ++i)
    {
        float visible = 1.0 - smoothstep(0.15, 0.6, footprint * frequency);
        if (visible > 0.0)
        {
            vec2 drift = vec2(cos(angle), sin(angle)) * time *
                         p.ocean.speed * sqrt(9.81 / (6.28 * frequency));
            // Waves are longer across the wind than along it.
            mat2 stretch = mat2(0.7, 0.0, 0.0, 1.15) * rotation;
            vec3  n      = noise(stretch * (xz + drift) * frequency);
            float soft   = sqrt(n.x * n.x + 0.005);
            float ridge  = 1.0 - soft;
            vec2  dn     = transpose(stretch) * n.yz;
            slope += visible * steepness * 2.0 * ridge * (-n.x / soft) * dn;
        }
        variance += (1.0 - visible * visible) * steepness * steepness * 0.5;

        rotation = turn * rotation;
        frequency *= 1.93;
        steepness *= 0.88;
        angle += 2.39996;
    }
    return vec3(slope, variance);
}

// Is the world position inside the dry part of a boat? Same outline as the
// hull mesh: a box with a pointed bow (+Z).
bool insideHull(vec3 world)
{
    for (uint i = 0u; i < p.ocean.hullCount; ++i)
    {
        vec3  q      = (p.ocean.worldToHull[i] * vec4(world, 1.0)).xyz;
        float length = p.ocean.hullHalfLength;
        float taper  = clamp((length - q.z) / (length * 0.6), 0.0, 1.0);
        if (abs(q.z) < length && abs(q.x) < p.ocean.hullHalfWidth * taper &&
            q.y > p.ocean.hullFloor && q.y < p.ocean.hullRim)
            return true;
    }
    return false;
}
