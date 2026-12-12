#version 450

// Per-pixel motion blur along the G-buffer velocity. `scene` is a copy of the
// opaque HDR scene taken before this pass; the result is written back into
// the scene image. `velocity` is the pixel displacement of the surface between
// the previous and the current frame at render resolution (see
// Include/velocity.inc).

layout (location = 0) in vec2 inUV;
layout (location = 0) out vec4 outColor;

layout (set = 0, binding = 0) uniform sampler2D uScene;
layout (set = 0, binding = 1) uniform sampler2D uVelocity;

layout (push_constant) uniform Params {
    vec2  texel;     // 1 / resolution
    float shutter;   // fraction of the frame interval that is blurred
    float maxPixels; // clamp on the blur length, in pixels
    vec2  jitter;    // upscaler jitter carried by the velocity (pixels)
} pc;

const int kSamples = 12;

void main() {
    // Velocity is in pixels of the velocity target; back to UV for sampling.
    // With FSR the velocity includes the projection jitter; remove it so the
    // blur follows the scene's motion only. Zero marks pixels the G-buffer did
    // not write (sky) and is left alone.
    vec2 vPx = texture(uVelocity, inUV).rg;
    if (dot(vPx, vPx) > 0.0)
        vPx -= pc.jitter;
    vec2 v = vPx / vec2(textureSize(uVelocity, 0)) * pc.shutter;

    // v / texel is the length in pixels.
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
