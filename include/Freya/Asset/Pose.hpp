#pragma once

#include "Freya/Export.hpp"

#include "Freya/Asset/AnimationClip.hpp"
#include "Freya/Asset/Mesh.hpp"
#include "Freya/Asset/Skeleton.hpp"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace FREYA_NAMESPACE
{
    /**
     * @brief Per-joint local TRS (animation / blend space).
     */
    struct FRA_API JointTRS
    {
        glm::vec3 translation { 0.f };
        glm::quat rotation { 1.f, 0.f, 0.f, 0.f };
        glm::vec3 scale { 1.f };

        [[nodiscard]] glm::mat4 ToMatrix() const;
    };

    /**
     * @brief Local-space pose (one JointTRS per skeleton joint).
     */
    struct FRA_API LocalPose
    {
        std::vector<JointTRS> joints;

        void                        Resize(std::uint32_t jointCount);
        [[nodiscard]] std::uint32_t Size() const
        {
            return static_cast<std::uint32_t>(joints.size());
        }
    };

    /**
     * @brief Per-joint overlay weights in [0,1] for layered blending.
     */
    struct FRA_API BoneMask
    {
        std::vector<float> weights;

        void Resize(std::uint32_t jointCount, float fill = 0.f);
        [[nodiscard]] std::uint32_t Size() const
        {
            return static_cast<std::uint32_t>(weights.size());
        }

        void SetJoint(std::uint32_t joint, float weight);
        /** Set `root` and all descendants to `weight`. */
        void SetSubtree(const Skeleton& skeleton, std::uint32_t root,
                        float weight);

        static BoneMask Filled(std::uint32_t jointCount, float weight);
    };

    /**
     * @brief Root-bone delta between two clip times (for root motion).
     */
    struct RootMotionDelta
    {
        glm::vec3 translation { 0.f };
        glm::quat rotation { 1.f, 0.f, 0.f, 0.f };
    };

    struct BakedClip;

    /**
     * @brief Clip sample on a 1D blend axis (e.g. Speed 0/1/2).
     *
     * When `baked` is set, EvaluateBlend1D / AnimGraph sample from the bake
     * instead of keyframe channels (`clip` still required for duration/events).
     */
    struct Blend1DSample
    {
        float                value         = 0.f;
        const AnimationClip* clip          = nullptr;
        const BakedClip*     baked         = nullptr;
        bool                 loop          = true;
        float                playbackSpeed = 1.f;
    };

    /**
     * @brief Adjacent samples + lerp t for a Blend1D parameter.
     *
     * Samples must be sorted ascending by `value`.
     */
    struct Blend1DSpan
    {
        std::uint32_t i0 = 0;
        std::uint32_t i1 = 0;
        float         t  = 0.f; ///< weight toward i1
    };

    /**
     * @brief Sample on a 2D blend space (e.g. Strafe × Speed).
     */
    struct Blend2DSample
    {
        glm::vec2            pos { 0.f };
        const AnimationClip* clip          = nullptr;
        const BakedClip*     baked         = nullptr;
        bool                 loop          = true;
        float                playbackSpeed = 1.f;
    };

    /**
     * @brief Triangle + barycentric weights for a Blend2D query.
     *
     * `w0+w1+w2 == 1` (within float error). Degenerate cases use one or two
     * samples (`i2 == i0` and `w2 == 0`).
     */
    struct Blend2DTriangle
    {
        std::uint32_t i0 = 0;
        std::uint32_t i1 = 0;
        std::uint32_t i2 = 0;
        float         w0 = 1.f;
        float         w1 = 0.f;
        float         w2 = 0.f;
    };

    /** First joint whose name contains `needle`, or -1. */
    [[nodiscard]] FRA_API std::int32_t FindJointIndex(const Skeleton&  skeleton,
                                                      std::string_view needle);

    /** Rest pose from skeleton.restLocal (decomposed). */
    FRA_API LocalPose RestLocalPose(const Skeleton& skeleton);
    FRA_API void RestLocalPoseInto(const Skeleton& skeleton, LocalPose& out);

    /**
     * @brief Sample clip into local TRS (looping when loop=true).
     *
     * Missing tracks keep the rest-pose component.
     */
    FRA_API LocalPose SampleClip(const Skeleton&      skeleton,
                                 const AnimationClip& clip, float timeSec,
                                 bool loop = true);
    FRA_API void      SampleClipInto(const Skeleton&      skeleton,
                                     const AnimationClip& clip, float timeSec,
                                     LocalPose& out, bool loop = true);

    /** Nlerp / slerp blend of two local poses (t in [0,1]). */
    FRA_API LocalPose BlendLocalPoses(const LocalPose& a, const LocalPose& b,
                                      float t);

    /**
     * @brief Layer `overlay` onto `base` using per-joint mask * layerWeight.
     *
     * `out[j] = lerp(base[j], overlay[j], mask[j] * layerWeight)`.
     */
    FRA_API LocalPose
    BlendMasked(const LocalPose& base, const LocalPose& overlay,
                const BoneMask& mask, float layerWeight = 1.f);

    /**
     * @brief Additive layer: apply (additive − reference) onto `base`.
     *
     * Rotation: `out = slerp(I, add * inverse(ref), w) * base`.
     * Translation/scale: `base + (add − ref) * w`.
     * Optional mask scales per-joint weight (same idea as BlendMasked).
     */
    FRA_API LocalPose BlendAdditive(const LocalPose& base,
                                    const LocalPose& additive,
                                    const LocalPose& reference, float weight);

    FRA_API LocalPose BlendAdditive(
        const LocalPose& base, const LocalPose& additive,
        const LocalPose& reference, const BoneMask& mask,
        float layerWeight = 1.f);

    /**
     * @brief Resolve which two Blend1D samples to lerp for `param`.
     *
     * `values` must be sorted ascending. Empty → {0,0,0}.
     */
    FRA_API Blend1DSpan ResolveBlend1D(std::span<const float> values,
                                       float                  param);

    /**
     * @brief Sample and blend clips along a 1D parameter (Idle↔Walk↔Run).
     *
     * `times` is per-sample playback time. Resized to samples.size() if empty.
     */
    FRA_API LocalPose EvaluateBlend1D(const Skeleton&                skeleton,
                                      std::span<const Blend1DSample> samples,
                                      std::span<float> times, float param);

    /** Advance each sample's time by dt * playbackSpeed (with loop wrap). */
    FRA_API void AdvanceBlend1DTimes(std::span<const Blend1DSample> samples,
                                     std::span<float> times, float dt);

    /**
     * @brief Advance a shared normalized phase for Blend1D locomotion sync.
     *
     * Uses the active span at `param`: phase rate is the lerp of the two
     * samples' (playbackSpeed / duration). Keeps Walk/Run feet aligned while
     * blending. Returns the wrapped phase in [0,1).
     */
    [[nodiscard]] FRA_API float AdvanceBlend1DPhase(
        std::span<const Blend1DSample> samples, float param, float phase,
        float dt);

    /** Write times[i] = phase * duration[i] for every sample with a clip. */
    FRA_API void WriteBlend1DTimesFromPhase(
        std::span<const Blend1DSample> samples, std::span<float> times,
        float phase);

    /**
     * @brief Resolve triangle / barycentric weights for a Blend2D query.
     *
     * Brute-force triangles over the sample cloud (fine for small N). Outside
     * the hull snaps to the nearest sample.
     */
    FRA_API Blend2DTriangle ResolveBlend2D(std::span<const glm::vec2> positions,
                                           glm::vec2                  param);

    FRA_API LocalPose EvaluateBlend2D(const Skeleton&                skeleton,
                                      std::span<const Blend2DSample> samples,
                                      std::span<float> times, glm::vec2 param);

    FRA_API void AdvanceBlend2DTimes(std::span<const Blend2DSample> samples,
                                     std::span<float> times, float dt);

    [[nodiscard]] FRA_API float AdvanceBlend2DPhase(
        std::span<const Blend2DSample> samples, glm::vec2 param, float phase,
        float dt);

    FRA_API void WriteBlend2DTimesFromPhase(
        std::span<const Blend2DSample> samples, std::span<float> times,
        float phase);

    /** Local → global joint matrices. */
    FRA_API std::vector<glm::mat4> LocalToGlobal(const Skeleton&  skeleton,
                                                 const LocalPose& local);
    FRA_API void LocalToGlobalInto(const Skeleton&         skeleton,
                                   const LocalPose&        local,
                                   std::vector<glm::mat4>& out);

    /**
     * @brief Model matrix for a submesh, given the joint globals of a pose.
     *
     * Rigid submeshes return `joints[attachJoint] * attachTransform`, or
     * just `attachTransform` when they have no joint ancestor. Skinned
     * submeshes return `attachTransform` (identity): their vertices are
     * already placed by the skin palette from PoseToSkinMatrices.
     *
     * `joints` comes from LocalToGlobal on the same skeleton.
     */
    [[nodiscard]] FRA_API glm::mat4 SubmeshModelTransform(
        const ModelSubmesh& submesh, std::span<const glm::mat4> joints);

    /** Local → GPU skin matrices (global * inverseBind). */
    FRA_API std::vector<glm::mat4> PoseToSkinMatrices(const Skeleton&  skeleton,
                                                      const LocalPose& local);
    FRA_API void PoseToSkinMatricesInto(const Skeleton&         skeleton,
                                        const LocalPose&        local,
                                        std::vector<glm::mat4>& out);

    /**
     * @brief Delta of the first root joint (parent < 0) between t0 and t1.
     *
     * Handles looping when `loop` and duration > 0 (unwraps wrap-around).
     */
    FRA_API RootMotionDelta
    ExtractRootDelta(const Skeleton& skeleton, const AnimationClip& clip,
                     float t0, float t1, bool loop = true);

} // namespace FREYA_NAMESPACE
