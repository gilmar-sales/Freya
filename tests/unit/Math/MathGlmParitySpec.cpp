// Parity of fra math against glm (kept only as a reference oracle).
// glm reference: same conventions as fra (radians, depth 0..1).
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <Freya/Math/Math.hpp>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/quaternion.hpp>

#include <gtest/gtest.h>

#include <random>
#include <unordered_set>

namespace
{
    constexpr float kTol = 1e-4f;

    fra::Vec3 F(const glm::vec3& v)
    {
        return { v.x, v.y, v.z };
    }

    void ExpectMat(const fra::Mat4& a, const glm::mat4& b)
    {
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j)
                EXPECT_NEAR(a[i][j], b[i][j], kTol * (1.0f + std::abs(b[i][j])))
                    << "[" << i << "][" << j << "]";
    }

    class Rng
    {
      public:
        float f(float lo = -5, float hi = 5)
        {
            return std::uniform_real_distribution<float>(lo, hi)(gen);
        }
        glm::vec3 v3() { return { f(), f(), f() }; }

      private:
        std::mt19937 gen { 1234 };
    };
} // namespace

TEST(MathGlmParity, VectorOps)
{
    Rng r;
    for (int i = 0; i < 200; ++i)
    {
        const glm::vec3 a = r.v3(), b = r.v3();
        EXPECT_NEAR(fra::Dot(F(a), F(b)), glm::dot(a, b), kTol);
        EXPECT_NEAR(fra::Length(F(a)), glm::length(a), kTol);
        EXPECT_NEAR(fra::Distance(F(a), F(b)), glm::distance(a, b), kTol);
        const glm::vec3 c = glm::cross(a, b);
        EXPECT_NEAR(fra::Cross(F(a), F(b)).y, c.y, kTol);
        const glm::vec3 n = glm::normalize(a);
        EXPECT_NEAR(fra::Normalize(F(a)).x, n.x, kTol);
        EXPECT_NEAR(fra::Mix(F(a), F(b), 0.3f).z, glm::mix(a, b, 0.3f).z, kTol);
    }
}

TEST(MathGlmParity, TransformsAndProjections)
{
    Rng r;
    for (int i = 0; i < 100; ++i)
    {
        const glm::vec3 t = r.v3(), s = r.v3(), ax = r.v3();
        const float     ang  = r.f(-3, 3);
        const glm::mat4 base = glm::rotate(
            glm::translate(glm::mat4(1), r.v3()), 0.7f, glm::normalize(r.v3()));
        const fra::Mat4 fbase = [&] {
            fra::Mat4 m;
            for (int a = 0; a < 4; ++a)
                for (int b = 0; b < 4; ++b)
                    m[a][b] = base[a][b];
            return m;
        }();
        ExpectMat(fra::Translate(fbase, F(t)), glm::translate(base, t));
        ExpectMat(fra::Scale(fbase, F(s)), glm::scale(base, s));
        ExpectMat(fra::Rotate(fbase, ang, F(ax)), glm::rotate(base, ang, ax));
        ExpectMat(fra::LookAt(F(t), F(s), { 0, 1, 0 }),
                  glm::lookAt(t, s, glm::vec3(0, 1, 0)));
        ExpectMat(fra::Inverse(fbase), glm::inverse(base));
        ExpectMat(fra::InverseTranspose(fbase), glm::inverseTranspose(base));
        ExpectMat(fra::Transpose(fbase), glm::transpose(base));
    }
    ExpectMat(fra::Perspective(1.0f, 16.0f / 9.0f, 0.1f, 500.0f),
              glm::perspective(1.0f, 16.0f / 9.0f, 0.1f, 500.0f));
    // Reverse-Z (near > far)
    ExpectMat(fra::Perspective(1.0f, 1.5f, 500.0f, 0.1f),
              glm::perspective(1.0f, 1.5f, 500.0f, 0.1f));
    ExpectMat(fra::Ortho(-4, 4, -3, 3, 0.1f, 50.0f),
              glm::ortho(-4.0f, 4.0f, -3.0f, 3.0f, 0.1f, 50.0f));
}

TEST(MathGlmParity, Quaternions)
{
    Rng r;
    for (int i = 0; i < 100; ++i)
    {
        const glm::vec3 ax = glm::normalize(r.v3());
        const float     a = r.f(-3, 3), b = r.f(-3, 3);
        const glm::quat gq = glm::angleAxis(a, ax),
                        gp = glm::angleAxis(b, glm::normalize(r.v3()));
        const fra::Quat fq = fra::AngleAxis(a, F(ax));
        EXPECT_NEAR(fq.w, gq.w, kTol);
        EXPECT_NEAR(fq.x, gq.x, kTol);

        const glm::vec3 v  = r.v3();
        const fra::Vec3 rv = fq * F(v);
        const glm::vec3 gv = gq * v;
        EXPECT_NEAR(rv.x, gv.x, kTol);
        EXPECT_NEAR(rv.z, gv.z, kTol);

        ExpectMat(fra::ToMat4(fq), glm::mat4_cast(gq));

        const glm::quat gm = glm::slerp(gq, gp, 0.37f);
        const fra::Quat fp { gp.x, gp.y, gp.z, gp.w };
        const fra::Quat fm = fra::Slerp(fq, fp, 0.37f);
        EXPECT_NEAR(
            std::abs(fm.x * gm.x + fm.y * gm.y + fm.z * gm.z + fm.w * gm.w),
            1.0f, kTol);
    }
}

TEST(MathGlmParity, PackHalfAndHash)
{
    EXPECT_EQ(fra::PackHalf2x16({ 1.5f, -0.25f }),
              glm::packHalf2x16(glm::vec2(1.5f, -0.25f)));
    const fra::Vec2 u = fra::UnpackHalf2x16(fra::PackHalf2x16({ 0.5f, 2.0f }));
    EXPECT_EQ(u, fra::Vec2(0.5f, 2.0f));

    std::unordered_set<fra::Vec3> set;
    set.insert({ 1, 2, 3 });
    EXPECT_TRUE(set.contains({ 1, 2, 3 }));
    EXPECT_FALSE(set.contains({ 3, 2, 1 }));
}
