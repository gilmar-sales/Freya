#version 450

layout (binding = 0) uniform sampler2D inOpaque;
layout (binding = 1) uniform sampler2D inAccum;
layout (binding = 2) uniform sampler2D inReveal;
layout (binding = 3) uniform sampler2D inVelocityAccum;

layout (location = 0) in vec2 inUV;
layout (location = 0) out vec4 outColor;
// Upscaler reactive mask: coverage of the translucent layer at this pixel.
layout (location = 1) out float outReactive;
// Transparency and composition mask (FSR): same coverage, read as history
// protection instead of accumulation weight.
layout (location = 2) out float outTransparencyComposition;
// Coverage-weighted pixel velocity of the translucent layer (for the
// foremost-surface velocity fed to the upscaler).
layout (location = 3) out vec2 outTranslucentVelocity;

const float kVelocityWeight = 3e3; // must match oit_accum.frag

void main() {
    vec3 opaque = texture(inOpaque, inUV).rgb;
    vec4 accum = texture(inAccum, inUV);
    float reveal = texture(inReveal, inUV).r;

    vec3 glass = accum.rgb / max(accum.a, 1e-5);
    float alpha = 1.0 - clamp(reveal, 0.0, 1.0);

    outColor = vec4(glass * alpha + opaque * (1.0 - alpha), 1.0);
    outReactive = alpha;
    outTransparencyComposition = alpha;

    float weightSum = accum.a / kVelocityWeight;
    vec2 velocitySum = texture(inVelocityAccum, inUV).rg;
    outTranslucentVelocity =
        weightSum > 1e-6 ? velocitySum / weightSum : vec2(0.0);
}
