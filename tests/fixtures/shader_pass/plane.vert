#version 450
#extension GL_GOOGLE_include_directive : require
#include "freya_pass.inc"

FREYA_PARAMS {
    vec3 color;
    uint tex;
    float height; // distance of the plane from the camera along -Z
} p;

// A CameraGrid stood upright: the grid's XZ becomes XY at z = p.height.
void main()
{
    vec2 xz = freyaGridXZ(gl_VertexIndex);
    gl_Position = freya.viewProj * vec4(xz, p.height, 1.0);
}
