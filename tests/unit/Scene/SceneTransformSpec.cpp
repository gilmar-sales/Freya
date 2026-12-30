#include "Support/AnimationFixtures.hpp"
#include <Freya/Math/Math.hpp>

#include <Freya/Asset/SceneTransform.hpp>

TEST(SceneTransform, DefaultAndIdentityMatrixAreIdentity)
{
    fra::test::ExpectMatrixNear(
        fra::SceneTransform {}.ToMatrix(), fra::Mat4(1.f));
    fra::test::ExpectMatrixNear(
        fra::SceneTransform::FromMatrix(fra::Mat4(1.f)).ToMatrix(),
        fra::Mat4(1.f));
}

TEST(SceneTransform, MatrixCompositionUsesTrsOrder)
{
    fra::SceneTransform transform;
    transform.position = { 3, 4, 5 };
    transform.scale    = { 2, 3, 4 };
    transform.rotation = fra::AngleAxis(fra::Radians(90.f), fra::Vec3(0, 0, 1));
    fra::test::ExpectVecNear(
        fra::Vec3(transform.ToMatrix() * fra::Vec4(1, 0, 0, 1)), { 3, 6, 5 });
}

TEST(SceneTransform, PositiveNonuniformScaleRoundTripsAcrossRotations)
{
    for (float angle : { 0.f, 0.3f, 1.5f, 3.f })
    {
        SCOPED_TRACE(angle);
        fra::SceneTransform transform;
        transform.position = { -7, 2, 11 };
        transform.scale    = { 0.5f, 3.f, 7.f };
        transform.rotation =
            fra::AngleAxis(angle, fra::Normalize(fra::Vec3(1, 2, 3)));
        const auto restored =
            fra::SceneTransform::FromMatrix(transform.ToMatrix());
        fra::test::ExpectVecNear(restored.position, transform.position);
        fra::test::ExpectVecNear(restored.scale, transform.scale);
        fra::test::ExpectRotationNear(restored.rotation, transform.rotation);
        fra::test::ExpectMatrixNear(restored.ToMatrix(), transform.ToMatrix());
    }
}

// A reflection survives as one negative scale.
TEST(SceneTransform, MirroredMatrixRoundTrips)
{
    for (int axis = 0; axis < 3; ++axis)
    {
        SCOPED_TRACE(axis);
        fra::SceneTransform transform;
        transform.position = { 1, -2, 3 };
        transform.scale    = { 2.f, 3.f, 4.f };
        transform.rotation =
            fra::AngleAxis(0.7f, fra::Normalize(fra::Vec3(1, 2, 3)));
        auto matrix         = transform.ToMatrix();
        matrix[axis]        = matrix[axis] * -1.0f;
        const auto restored = fra::SceneTransform::FromMatrix(matrix);
        EXPECT_LT(restored.scale.x * restored.scale.y * restored.scale.z, 0.f);
        fra::test::ExpectMatrixNear(restored.ToMatrix(), matrix);
    }
}
