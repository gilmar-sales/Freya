// Game shader hook. Keep the signature and use a distinct ID per effect.
vec3 customUiColor(int id, vec2 uv, vec3 base, vec3 accent, float phase)
{
    if (id == 0)
    {
        vec2 p = uv - 0.5;
        float wave = sin(32.0 * length(p) - phase * 12.56637);
        float halo = smoothstep(0.45, 1.0, wave);
        return base * (0.85 + 0.15 * wave) + accent * halo * 0.38;
    }
    return base;
}
