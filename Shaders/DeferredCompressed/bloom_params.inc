// Matches BloomPass::Push.
layout(push_constant) uniform PushConstants {
    float bloomThreshold;
    float bloomExtractScale;
    float bloomScatter;
    float filterRadius;
} pc;
