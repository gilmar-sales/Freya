#ifndef FREYA_FRAME_INC
#define FREYA_FRAME_INC

#extension GL_EXT_scalar_block_layout : require

// Mirror of PassFrameData (src/Freya/Core/Passes/ShaderPassHost.hpp).
layout(scalar, set = 0, binding = 0) uniform FreyaFrame {
    mat4  viewProj;       // use for gl_Position
    mat4  invViewProj;
    mat4  motionViewProj; // current, matching prevViewProj
    mat4  prevViewProj;
    vec3  cameraPos;
    float time;
    vec2  renderSize;
    float prevTime;
    uint  reverseZ;
    float gridSpacing;
    float gridExtent;
    uint  gridCells;
    uint  queryCount;
} freya;

// The application's Params struct, in C++ layout (scalar).
// Usage: FREYA_PARAMS { float height; vec3 color; uint tex; } p;
#define FREYA_PARAMS layout(scalar, set = 0, binding = 1) uniform FreyaParams

#endif
