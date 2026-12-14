#version 450

// Adds the SSR delta (ssr.comp) to the lit scene. Blended ONE + ONE onto the
// scene colour, so a zero delta leaves the image untouched and a negative one
// removes the IBL specular that the reflection replaces.

layout (location = 0) in vec2 inUV;
layout (location = 0) out vec4 outColor;

layout (set = 0, binding = 0) uniform sampler2D ssrDelta;

void main() {
    outColor = vec4(texture(ssrDelta, inUV).rgb, 0.0);
}
