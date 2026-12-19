// Jimenez 13-tap filter. The centre box carries half the weight, the
// four overlapping outer boxes share the other half. The caller supplies
// the sample transform and box weighting for the first or later reductions.
vec3 bloomFilter(vec2 uv, vec2 stepUV) {
    vec3 a = bloomTap(uv + stepUV * vec2(-2, -2));
    vec3 b = bloomTap(uv + stepUV * vec2( 0, -2));
    vec3 c = bloomTap(uv + stepUV * vec2( 2, -2));
    vec3 d = bloomTap(uv + stepUV * vec2(-1, -1));
    vec3 e = bloomTap(uv + stepUV * vec2( 1, -1));
    vec3 f = bloomTap(uv + stepUV * vec2(-2,  0));
    vec3 g = bloomTap(uv);
    vec3 h = bloomTap(uv + stepUV * vec2( 2,  0));
    vec3 i = bloomTap(uv + stepUV * vec2(-1,  1));
    vec3 j = bloomTap(uv + stepUV * vec2( 1,  1));
    vec3 k = bloomTap(uv + stepUV * vec2(-2,  2));
    vec3 l = bloomTap(uv + stepUV * vec2( 0,  2));
    vec3 m = bloomTap(uv + stepUV * vec2( 2,  2));

    vec4 sum = bloomBox((d + e + i + j) * 0.25) * 4.0;
    sum += bloomBox((a + b + f + g) * 0.25);
    sum += bloomBox((b + c + g + h) * 0.25);
    sum += bloomBox((f + g + k + l) * 0.25);
    sum += bloomBox((g + h + l + m) * 0.25);
    return sum.rgb / sum.a;
}
