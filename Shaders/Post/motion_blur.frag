#version 450

// Per-pixel motion blur along the G-buffer velocity. `scene` is a copy of the
// opaque HDR scene taken before this pass; the result is written back into
// the scene image. `velocity` is the UV-space displacement of the surface
// between the previous and the current frame (see Include/velocity.inc).

layout (location = 0) in vec2 inUV;
layout (location = 0) out vec4 outColor;

layout (set = 0, binding = 0) uniform sampler2D uScene;
layout (set = 0, binding = 1) uniform sampler2D uVelocity;

layout (push_constant) uniform Params {
    vec2  texel;     // 1 / resolution
    float shutter;   // fraction of the frame interval that is blurred
    float maxPixels; // clamp on the blur length, in pixels
} pc;

const int kSamples = 12;

void main() {
    vec2 v = texture(uVelocity, inUV).rg * pc.shutter;

    // Velocity is in UV units; v / texel is the length in pixels.
    float lengthPx = length(v / pc.texel);
    if (lengthPx > pc.maxPixels)
        v *= pc.maxPixels / lengthPx;

    // Centre sample plus kSamples taps spread symmetrically around it, so the
    // blur neither drags the object nor shifts it. Zero velocity (sky, pixels
    // not written by the G-buffer) reduces to the centre sample.
    vec3 sum = texture(uScene, inUV).rgb;
    for (int i = 0; i < kSamples; ++i) {
        float t = (float(i) + 0.5) / float(kSamples) - 0.5;
        sum += texture(uScene, inUV + v * t).rgb;
    }

    outColor = vec4(sum / float(kSamples + 1), 1.0);
}
