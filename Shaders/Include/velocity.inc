#ifndef VELOCITY_INC
#define VELOCITY_INC

// Pixel motion vector of the render target from the xyw of the current and
// previous clip positions. Producers (gbuffer.vert) pre-scale clip xy by the
// render size, so the result is (previous - current) in pixels, Y down. That
// is the sign XeSS and FSR both expect (checked against the XeSS VK sample,
// which writes prev - cur). Motion blur samples symmetrically, so the sign does
// not change its result.
// Producers interpolate clip xyw (linear in screen space under
// perspective-correct interpolation) and divide per pixel: dividing per vertex
// breaks for triangles crossing the near plane, where w <= 0 at a vertex.
// A previous position behind the camera has no valid reprojection: report no
// motion instead of a garbage vector.
vec2 VelocityFromClip(vec3 currClipXYW, vec3 prevClipXYW)
{
    if (currClipXYW.z <= 1e-5 || prevClipXYW.z <= 1e-5)
        return vec2(0.0);
    return (prevClipXYW.xy / prevClipXYW.z - currClipXYW.xy / currClipXYW.z) *
           0.5;
}

#endif
