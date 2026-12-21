#include "Freya/Asset/Rig.hpp"

#include <algorithm>
#include <cmath>

#include "Freya/Math/Math.hpp"
namespace FREYA_NAMESPACE
{
    namespace
    {
        Quat quatFromTo(Vec3 from, Vec3 to)
        {
            from          = Normalize(from);
            to            = Normalize(to);
            const float d = Dot(from, to);
            if (d > 0.9999f)
                return Quat::Identity();
            if (d < -0.9999f)
            {
                Vec3 axis = Cross(Vec3(1.f, 0.f, 0.f), from);
                if (Dot(axis, axis) < 1e-8f)
                    axis = Cross(Vec3(0.f, 1.f, 0.f), from);
                return AngleAxis(Pi, Normalize(axis));
            }
            const Vec3 axis = Cross(from, to);
            Quat       q(axis.x, axis.y, axis.z, d + 1.f);
            return Normalize(q);
        }

        Mat4 parentWorld(const Skeleton&          skeleton,
                         const std::vector<Mat4>& global,
                         const std::uint32_t      joint,
                         const Mat4&              modelWorld)
        {
            if (joint >= skeleton.parents.size())
                return modelWorld;
            const auto p = skeleton.parents[joint];
            if (p < 0)
                return modelWorld;
            return modelWorld * global[static_cast<std::uint32_t>(p)];
        }

        float length2(const Vec3& v)
        {
            return Dot(v, v);
        }

        Quat quatFromMatOrtho(const Mat4& m)
        {
            Vec3       c0(m[0]);
            Vec3       c1(m[1]);
            const Vec3 c2src(m[2]);
            c0 = Normalize(c0);
            c1 = c1 - Dot(c0, c1) * c0;
            if (length2(c1) < 1e-10f)
            {
                Vec3 tmp =
                    std::abs(c0.y) < 0.9f ? Vec3(0, 1, 0) : Vec3(1, 0, 0);
                c1 = Normalize(Cross(tmp, c0));
            }
            else
                c1 = Normalize(c1);
            Vec3 c2 = Cross(c0, c1);
            if (Dot(c2, c2src) < 0.f)
            {
                c1 = -c1;
                c2 = -c2;
            }
            return Normalize(ToQuat(Mat3(c0, c1, c2)));
        }

        /**
         * @brief Clamp aim direction around `forward` with yaw/pitch limits.
         *
         * Yaw about world-up×forward (right); pitch about that right.
         * Avoids quat→euler round-trips for CPU/GPU parity.
         */
        Vec3 clampAimDirection(Vec3 forward, Vec3 toTarget, const float maxYaw,
                               const float maxPitch)
        {
            forward    = Normalize(forward);
            toTarget   = Normalize(toTarget);
            Vec3 right = Cross(Vec3(0.f, 1.f, 0.f), forward);
            if (length2(right) < 1e-8f)
                right = Cross(Vec3(1.f, 0.f, 0.f), forward);
            right             = Normalize(right);
            const Vec3  up    = Cross(forward, right);
            const float x     = Dot(toTarget, right);
            const float y     = Dot(toTarget, up);
            const float z     = Dot(toTarget, forward);
            float       yaw   = std::atan2(x, z);
            float       pitch = std::atan2(y, std::sqrt(x * x + z * z));
            yaw               = std::clamp(yaw, -maxYaw, maxYaw);
            pitch             = std::clamp(pitch, -maxPitch, maxPitch);
            const float cp    = std::cos(pitch);
            const float sp    = std::sin(pitch);
            const float cy    = std::cos(yaw);
            const float sy    = std::sin(yaw);
            const Vec3  local(sy * cp, sp, cy * cp);
            return Normalize(
                right * local.x + up * local.y + forward * local.z);
        }

        void setLocalRotation(LocalPose& local, const std::uint32_t joint,
                              const Quat& worldRot, const Mat4& parentW,
                              const float weight)
        {
            if (joint >= local.Size())
                return;
            const Quat parentQ      = quatFromMatOrtho(parentW);
            const Quat desiredLocal = Normalize(Inverse(parentQ) * worldRot);
            local.joints[joint].rotation = Normalize(
                Slerp(local.joints[joint].rotation, desiredLocal, weight));
        }
    } // namespace

    std::int32_t FindRootJoint(const Skeleton& skeleton)
    {
        for (std::uint32_t i = 0; i < skeleton.JointCount(); ++i)
        {
            if (i < skeleton.parents.size() && skeleton.parents[i] < 0)
                return static_cast<std::int32_t>(i);
        }
        return skeleton.JointCount() > 0 ? 0 : -1;
    }

    bool ApplyLookAt(const Skeleton& skeleton, LocalPose& local,
                     const Mat4& modelWorld, const std::uint32_t joint,
                     const Vec3& targetWorld, const float weight,
                     const float maxYawRad, const float maxPitchRad,
                     const Vec3 localForward)
    {
        if (weight <= 0.f || joint >= local.Size() ||
            joint >= skeleton.JointCount())
            return false;

        const auto global   = LocalToGlobal(skeleton, local);
        const auto pw       = parentWorld(skeleton, global, joint, modelWorld);
        const auto jw       = modelWorld * global[joint];
        const auto eye      = Vec3(jw[3]);
        Vec3       toTarget = targetWorld - eye;
        if (length2(toTarget) < 1e-10f)
            return false;
        toTarget = Normalize(toTarget);

        const Quat worldRot = quatFromMatOrtho(jw);
        const Vec3 forward  = Normalize(worldRot * Normalize(localForward));

        if (maxYawRad >= 0.f)
            toTarget =
                clampAimDirection(forward, toTarget, maxYawRad, maxPitchRad);
        const Quat delta        = quatFromTo(forward, toTarget);
        const Quat desiredWorld = Normalize(delta * worldRot);

        const float w = std::clamp(weight, 0.f, 1.f);
        setLocalRotation(local, joint, desiredWorld, pw, w);
        return true;
    }

    bool SolveTwoBoneIK(const Skeleton& skeleton, LocalPose& local,
                        const Mat4& modelWorld, const TwoBoneChain& chain,
                        const Vec3& targetWorld, const Vec3& poleWorld,
                        const float weight)
    {
        if (weight <= 0.f)
            return false;
        const auto n = skeleton.JointCount();
        if (chain.root >= n || chain.mid >= n || chain.tip >= n ||
            chain.root >= local.Size() || chain.mid >= local.Size() ||
            chain.tip >= local.Size())
            return false;

        auto       global = LocalToGlobal(skeleton, local);
        const Vec3 rootW  = Vec3((modelWorld * global[chain.root])[3]);
        const Vec3 midW   = Vec3((modelWorld * global[chain.mid])[3]);
        const Vec3 tipW   = Vec3((modelWorld * global[chain.tip])[3]);

        const float lenA = Length(midW - rootW);
        const float lenB = Length(tipW - midW);
        if (lenA < 1e-6f || lenB < 1e-6f)
            return false;

        Vec3  toTarget = targetWorld - rootW;
        float dist     = Length(toTarget);
        if (dist < 1e-6f)
            return false;

        const float maxReach = lenA + lenB - 1e-4f;
        const float minReach = std::abs(lenA - lenB) + 1e-4f;
        dist                 = std::clamp(dist, minReach, maxReach);
        toTarget             = Normalize(toTarget) * dist;

        float cosMid =
            (lenA * lenA + lenB * lenB - dist * dist) / (2.f * lenA * lenB);
        cosMid               = std::clamp(cosMid, -1.f, 1.f);
        const float midAngle = Pi - std::acos(cosMid);

        Vec3 poleDir = poleWorld - rootW;
        Vec3 axis    = Cross(toTarget, poleDir);
        if (length2(axis) < 1e-8f)
            axis = Cross(toTarget, Vec3(0.f, 1.f, 0.f));
        if (length2(axis) < 1e-8f)
            axis = Cross(toTarget, Vec3(1.f, 0.f, 0.f));
        axis = Normalize(axis);

        float cosRoot =
            (lenA * lenA + dist * dist - lenB * lenB) / (2.f * lenA * dist);
        cosRoot               = std::clamp(cosRoot, -1.f, 1.f);
        const float rootAngle = std::acos(cosRoot);

        const Vec3 unitTarget = Normalize(toTarget);
        const Vec3 bentDir = Normalize(AngleAxis(rootAngle, axis) * unitTarget);

        const Vec3 desiredMid = rootW + bentDir * lenA;
        const Vec3 desiredTip = rootW + unitTarget * dist;

        {
            const Vec3 curDir = Normalize(midW - rootW);
            const Vec3 desDir = Normalize(desiredMid - rootW);
            const Quat dQ     = quatFromTo(curDir, desDir);
            const Mat4 jw     = modelWorld * global[chain.root];
            const Quat wr     = Normalize(dQ * quatFromMatOrtho(jw));
            const auto pw =
                parentWorld(skeleton, global, chain.root, modelWorld);
            setLocalRotation(local, chain.root, wr, pw,
                             std::clamp(weight, 0.f, 1.f));
        }

        global           = LocalToGlobal(skeleton, local);
        const Vec3 midW2 = Vec3((modelWorld * global[chain.mid])[3]);
        const Vec3 tipW2 = Vec3((modelWorld * global[chain.tip])[3]);
        {
            const Vec3 curDir = Normalize(tipW2 - midW2);
            const Vec3 desDir = Normalize(desiredTip - midW2);
            const Quat dQ     = quatFromTo(curDir, desDir);
            const Mat4 jw     = modelWorld * global[chain.mid];
            const Quat wr     = Normalize(dQ * quatFromMatOrtho(jw));
            const auto pw =
                parentWorld(skeleton, global, chain.mid, modelWorld);
            setLocalRotation(local, chain.mid, wr, pw,
                             std::clamp(weight, 0.f, 1.f));
        }

        (void) midAngle;
        return true;
    }

    Mat4 IntegrateRootMotion(const Mat4&            model,
                             const RootMotionDelta& delta,
                             const bool             planar)
    {
        Vec3 t = delta.translation;
        if (planar)
            t.y = 0.f;

        Mat4 out = Translate(Mat4(1.f), t) * model;
        if (planar)
        {
            const Vec3  fwd = delta.rotation * Vec3(0.f, 0.f, 1.f);
            const float yaw = std::atan2(fwd.x, fwd.z);
            if (std::abs(yaw) > 1e-5f)
            {
                const Vec3 pos(out[3]);
                out = Translate(Mat4(1.f), pos) *
                      Rotate(Mat4(1.f), yaw, Vec3(0.f, 1.f, 0.f)) *
                      Translate(Mat4(1.f), -pos) * out;
            }
        }
        return out;
    }

    void CancelRootTranslationXZ(const Skeleton& skeleton, LocalPose& local)
    {
        const auto root = FindRootJoint(skeleton);
        if (root < 0 || static_cast<std::uint32_t>(root) >= local.Size())
            return;
        auto& t = local.joints[static_cast<std::uint32_t>(root)].translation;
        t.x     = 0.f;
        t.z     = 0.f;
    }

    Mat4 DrivePlanarLocomotion(const Mat4& model,
                               const float metersPerSec,
                               const float dt,
                               const Vec3  localForward)
    {
        if (metersPerSec == 0.f || dt <= 0.f)
            return model;
        const Vec3 worldFwd = Normalize(Mat3(model) * Normalize(localForward));
        Vec3       planar(worldFwd.x, 0.f, worldFwd.z);
        if (length2(planar) < 1e-10f)
            return model;
        planar = Normalize(planar);
        return Translate(Mat4(1.f), planar * (metersPerSec * dt)) * model;
    }

} // namespace FREYA_NAMESPACE
