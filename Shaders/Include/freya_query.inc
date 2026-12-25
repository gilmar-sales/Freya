#ifndef FREYA_QUERY_INC
#define FREYA_QUERY_INC

// Compute shader of a ComputeQuery. Declare the buffers as
//   FREYA_QUERY_INPUT  { vec2 inputs[]; };
//   FREYA_QUERY_OUTPUT { MyResult outputs[]; };
// and process gl_GlobalInvocationID.x when it is below freya.queryCount.

#extension GL_GOOGLE_include_directive : require

#include "freya_frame.inc"

layout(local_size_x = 64) in;

#define FREYA_QUERY_INPUT \
    layout(scalar, set = 0, binding = 2) readonly buffer FreyaQueryInput
#define FREYA_QUERY_OUTPUT \
    layout(scalar, set = 0, binding = 3) writeonly buffer FreyaQueryOutput

#endif
