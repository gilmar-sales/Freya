#ifndef MATERIAL_GLOBALS_INC
#define MATERIAL_GLOBALS_INC

// Set with MaterialPool::SetGlobalParam. kMaterialGlobalParams entries.
layout(std430, set = 1, binding = 3) readonly buffer MaterialGlobalBuffer {
    vec4 materialGlobals[];
};

#endif
