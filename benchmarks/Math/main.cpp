// Compares fra math (Freya/Math) with glm on identical data.
// Run in Release: MathBench --benchmark_repetitions=10
// glm reference: same conventions as fra (radians, depth 0..1).
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <Freya/Math/Math.hpp>

#include <benchmark/benchmark.h>

#include <glm/glm.hpp>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstring>
#include <random>
#include <vector>

namespace
{
    constexpr std::size_t kN = 4096; // power of two, fits in L1/L2

    std::vector<float> Floats(std::size_t count, float lo, float hi)
    {
        std::mt19937                          gen(42);
        std::uniform_real_distribution<float> d(lo, hi);
        std::vector<float>                    v(count);
        for (auto& f : v)
            f = d(gen);
        return v;
    }

    // Same bytes for both libraries (identical column-major layout).
    template <typename T>
    std::vector<T> Pool(std::size_t floatsPerItem, float lo, float hi)
    {
        const auto     f = Floats(kN * floatsPerItem, lo, hi);
        std::vector<T> out(kN);
        std::memcpy(out.data(), f.data(), f.size() * sizeof(float));
        return out;
    }

    template <typename M>
    std::vector<M> Matrices()
    {
        auto v = Pool<M>(16, -2.0f, 2.0f);
        for (auto& m : v) // diagonal dominance keeps them invertible
            for (int i = 0; i < 4; ++i)
                m[i][i] += 6.0f;
        return v;
    }

    template <typename Q>
    std::vector<Q> Quats()
    {
        auto v = Pool<Q>(4, -1.0f, 1.0f);
        for (auto& q : v)
        {
            float* p = reinterpret_cast<float*>(&q);
            float  n = std::sqrt(
                p[0] * p[0] + p[1] * p[1] + p[2] * p[2] + p[3] * p[3]);
            for (int i = 0; i < 4; ++i)
                p[i] /= n;
        }
        return v;
    }

    // ---- generic bodies, instantiated per library ------------------------

    template <typename V, typename Op>
    void Unary(benchmark::State& st, Op op)
    {
        const auto  in = Pool<V>(sizeof(V) / 4, -4.0f, 4.0f);
        std::size_t i  = 0;
        for (auto _ : st)
        {
            auto r = op(in[i]);
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
        st.SetItemsProcessed(st.iterations());
    }

    template <typename V, typename Op>
    void Binary(benchmark::State& st, Op op)
    {
        const auto  a = Pool<V>(sizeof(V) / 4, -4.0f, 4.0f);
        const auto  b = Pool<V>(sizeof(V) / 4, 0.5f, 4.0f);
        std::size_t i = 0;
        for (auto _ : st)
        {
            auto r = op(a[i], b[(i + 7) & (kN - 1)]);
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
        st.SetItemsProcessed(st.iterations());
    }

    template <typename M, typename V4>
    void MatVecBatch(benchmark::State& st)
    {
        constexpr std::size_t kVerts = 1 << 16;
        const auto            m      = Matrices<M>()[0];
        std::vector<V4>       in(kVerts), out(kVerts);
        const auto            f = Floats(kVerts * 4, -10.0f, 10.0f);
        std::memcpy(in.data(), f.data(), f.size() * sizeof(float));
        for (auto _ : st)
        {
            for (std::size_t i = 0; i < kVerts; ++i)
                out[i] = m * in[i];
            benchmark::DoNotOptimize(out.data());
            benchmark::ClobberMemory();
        }
        st.SetItemsProcessed(st.iterations() * kVerts);
    }

    // 64-bone chain: world[i] = world[parent] * local[i]
    template <typename M>
    void BoneChain(benchmark::State& st)
    {
        constexpr int  kBones = 64;
        const auto     local  = Matrices<M>();
        std::vector<M> world(kBones);
        for (auto _ : st)
        {
            world[0] = local[0];
            for (int i = 1; i < kBones; ++i)
                world[i] = world[i - 1] * local[i];
            benchmark::DoNotOptimize(world.data());
            benchmark::ClobberMemory();
        }
        st.SetItemsProcessed(st.iterations() * kBones);
    }

    // ---- registration helpers --------------------------------------------

#define BENCH_PAIR(Name, FraType, GlmType, FraExpr, GlmExpr, Kind)             \
    static void Fra_##Name(benchmark::State& s)                                \
    {                                                                          \
        Kind<FraType>(s, FraExpr);                                             \
    }                                                                          \
    static void Glm_##Name(benchmark::State& s)                                \
    {                                                                          \
        Kind<GlmType>(s, GlmExpr);                                             \
    }                                                                          \
    BENCHMARK(Fra_##Name);                                                     \
    BENCHMARK(Glm_##Name)

    // Vec3
    BENCH_PAIR(
        Vec3Dot, fra::Vec3, glm::vec3,
        [](auto& a, auto& b) { return fra::Dot(a, b); },
        [](auto& a, auto& b) { return glm::dot(a, b); }, Binary);
    BENCH_PAIR(
        Vec3Cross, fra::Vec3, glm::vec3,
        [](auto& a, auto& b) { return fra::Cross(a, b); },
        [](auto& a, auto& b) { return glm::cross(a, b); }, Binary);
    BENCH_PAIR(
        Vec3Add, fra::Vec3, glm::vec3, [](auto& a, auto& b) { return a + b; },
        [](auto& a, auto& b) { return a + b; }, Binary);
    BENCH_PAIR(
        Vec3Mix, fra::Vec3, glm::vec3,
        [](auto& a, auto& b) { return fra::Mix(a, b, 0.3f); },
        [](auto& a, auto& b) { return glm::mix(a, b, 0.3f); }, Binary);
    BENCH_PAIR(
        Vec3Normalize, fra::Vec3, glm::vec3,
        [](auto& a) { return fra::Normalize(a); },
        [](auto& a) { return glm::normalize(a); }, Unary);
    BENCH_PAIR(
        Vec3Length, fra::Vec3, glm::vec3,
        [](auto& a) { return fra::Length(a); },
        [](auto& a) { return glm::length(a); }, Unary);

    // Mat4
    BENCH_PAIR(
        Mat4Mul, fra::Mat4, glm::mat4, [](auto& a, auto& b) { return a * b; },
        [](auto& a, auto& b) { return a * b; }, Binary);
    BENCH_PAIR(
        Mat4Inverse, fra::Mat4, glm::mat4,
        [](auto& a) { return fra::Inverse(a); },
        [](auto& a) { return glm::inverse(a); }, Unary);
    BENCH_PAIR(
        Mat4Transpose, fra::Mat4, glm::mat4,
        [](auto& a) { return fra::Transpose(a); },
        [](auto& a) { return glm::transpose(a); }, Unary);
    BENCH_PAIR(
        Mat4InverseTranspose, fra::Mat4, glm::mat4,
        [](auto& a) { return fra::InverseTranspose(a); },
        [](auto& a) { return glm::inverseTranspose(a); }, Unary);
    BENCH_PAIR(
        Mat4Translate, fra::Mat4, glm::mat4,
        [](auto& a) { return fra::Translate(a, { 1, 2, 3 }); },
        [](auto& a) { return glm::translate(a, glm::vec3(1, 2, 3)); }, Unary);
    BENCH_PAIR(
        Mat4Rotate, fra::Mat4, glm::mat4,
        [](auto& a) { return fra::Rotate(a, 0.7f, { 0, 1, 0 }); },
        [](auto& a) { return glm::rotate(a, 0.7f, glm::vec3(0, 1, 0)); },
        Unary);
    BENCH_PAIR(
        Mat4Scale, fra::Mat4, glm::mat4,
        [](auto& a) { return fra::Scale(a, { 2, 2, 2 }); },
        [](auto& a) { return glm::scale(a, glm::vec3(2)); }, Unary);

    // Quat
    BENCH_PAIR(
        QuatMul, fra::Quat, glm::quat, [](auto& a, auto& b) { return a * b; },
        [](auto& a, auto& b) { return a * b; }, Binary);
    BENCH_PAIR(
        QuatToMat4, fra::Quat, glm::quat,
        [](auto& a) { return fra::ToMat4(a); },
        [](auto& a) { return glm::mat4_cast(a); }, Unary);

    static void Fra_QuatSlerp(benchmark::State& s)
    {
        const auto  a = Quats<fra::Quat>();
        std::size_t i = 0;
        for (auto _ : s)
        {
            auto r = fra::Slerp(a[i], a[(i + 5) & (kN - 1)], 0.37f);
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
    }
    static void Glm_QuatSlerp(benchmark::State& s)
    {
        const auto  a = Quats<glm::quat>();
        std::size_t i = 0;
        for (auto _ : s)
        {
            auto r = glm::slerp(a[i], a[(i + 5) & (kN - 1)], 0.37f);
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
    }
    BENCHMARK(Fra_QuatSlerp);
    BENCHMARK(Glm_QuatSlerp);

    static void Fra_QuatRotateVec3(benchmark::State& s)
    {
        const auto  q = Quats<fra::Quat>();
        const auto  v = Pool<fra::Vec3>(3, -4, 4);
        std::size_t i = 0;
        for (auto _ : s)
        {
            auto r = q[i] * v[i];
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
    }
    static void Glm_QuatRotateVec3(benchmark::State& s)
    {
        const auto  q = Quats<glm::quat>();
        const auto  v = Pool<glm::vec3>(3, -4, 4);
        std::size_t i = 0;
        for (auto _ : s)
        {
            auto r = q[i] * v[i];
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
    }
    BENCHMARK(Fra_QuatRotateVec3);
    BENCHMARK(Glm_QuatRotateVec3);

    // Projection / view
    static void Fra_LookAtPerspective(benchmark::State& s)
    {
        const auto  p = Pool<fra::Vec3>(3, -10, 10);
        std::size_t i = 0;
        for (auto _ : s)
        {
            auto v = fra::LookAt(p[i], p[(i + 1) & (kN - 1)], { 0, 1, 0 });
            auto q = fra::Perspective(1.0f, 1.7f, 0.1f, 1000.0f);
            auto r = q * v;
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
    }
    static void Glm_LookAtPerspective(benchmark::State& s)
    {
        const auto  p = Pool<glm::vec3>(3, -10, 10);
        std::size_t i = 0;
        for (auto _ : s)
        {
            auto v =
                glm::lookAt(p[i], p[(i + 1) & (kN - 1)], glm::vec3(0, 1, 0));
            auto q = glm::perspective(1.0f, 1.7f, 0.1f, 1000.0f);
            auto r = q * v;
            benchmark::DoNotOptimize(r);
            i = (i + 1) & (kN - 1);
        }
    }
    BENCHMARK(Fra_LookAtPerspective);
    BENCHMARK(Glm_LookAtPerspective);

    // Realistic workloads
    BENCHMARK(MatVecBatch<fra::Mat4, fra::Vec4>)
        ->Name("Fra_TransformVertices64k");
    BENCHMARK(MatVecBatch<glm::mat4, glm::vec4>)
        ->Name("Glm_TransformVertices64k");
    BENCHMARK(BoneChain<fra::Mat4>)->Name("Fra_BoneChain64");
    BENCHMARK(BoneChain<glm::mat4>)->Name("Glm_BoneChain64");
} // namespace

BENCHMARK_MAIN();
