#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <exception>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    constexpr std::uint32_t kThreads = 4;
    constexpr std::uint32_t kMeshes  = 60;
    // 4 x 60 x 1500 vertices outgrow the initial 4 MB vertex buffer a few
    // times while frames that use it are in flight.
    constexpr std::uint32_t kVertices = 1500;

    std::string   gError;
    std::uint32_t gFramesWhileLoading = 0;
    bool          gFinished           = false;

    struct Created
    {
        fra::MeshHandle handle;
        float           id = 0.0f;
    };

    class MeshPoolConcurrencyApp final : public fra::AbstractApplication
    {
      public:
        explicit MeshPoolConcurrencyApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            mPool = GetRootServiceProvider()->GetService<fra::MeshPool>();
            for (std::uint32_t t = 0; t < kThreads; ++t)
            {
                mWorkers.emplace_back([this, t] {
                    try
                    {
                        for (std::uint32_t n = 0; n < kMeshes; ++n)
                            create(static_cast<float>(t * kMeshes + n + 1));
                    }
                    catch (const std::exception& ex)
                    {
                        std::lock_guard guard(mMutex);
                        gError = ex.what();
                    }
                    ++mDone;
                });
            }
        }

        void Update() override
        {
            const bool loading = mDone < kThreads;
            mRenderer->BeginFrame();
            mRenderer->EndFrame();
            if (loading)
            {
                ++gFramesWhileLoading;
                return;
            }
            if (!gFinished)
            {
                mWorkers.clear();
                check();
                gFinished = true;
                mWindow->Close();
            }
        }

      private:
        /// The size identifies the mesh, so a mixed-up record is noticed.
        void create(const float id)
        {
            std::vector<fra::Vertex>   vertices(kVertices);
            std::vector<std::uint32_t> indices(kVertices);
            for (std::uint32_t i = 0; i < kVertices; ++i)
            {
                vertices[i].position =
                    fra::Vec3(i % 3 == 0 ? id : 0.f, i % 3 == 1 ? id : 0.f,
                              static_cast<float>(i) / kVertices);
                vertices[i].normal = fra::Vec3(0.f, 0.f, 1.f);
                indices[i]         = i;
            }
            const auto handle =
                mPool->CreateMesh(vertices, indices, { .enabled = false });
            std::lock_guard guard(mMutex);
            mCreated.push_back({ handle, id });
        }

        void check()
        {
            if (mCreated.size() != kThreads * kMeshes)
            {
                gError += " missing meshes";
                return;
            }
            std::vector<std::pair<std::uint32_t, std::uint32_t>> ranges;
            for (const auto& [handle, id] : mCreated)
            {
                if (!mPool->Contains(handle))
                {
                    gError = "stale handle";
                    return;
                }
                const auto mesh = mPool->GetMesh(handle);
                if (mesh.aabbMax.x != id || mesh.indexCount != kVertices)
                    gError = "record of another mesh";
                ranges.emplace_back(mesh.vertexBufferOffset,
                                    mesh.vertexBufferOffset +
                                        mesh.vertexCount * sizeof(fra::Vertex));
            }
            std::ranges::sort(ranges);
            for (std::size_t i = 1; i < ranges.size(); ++i)
            {
                if (ranges[i].first < ranges[i - 1].second)
                    gError = "overlapping geometry";
            }
        }

        skr::Arc<fra::MeshPool>    mPool;
        std::mutex                 mMutex;
        std::vector<Created>       mCreated;
        std::atomic<std::uint32_t> mDone { 0 };
        std::vector<std::jthread>  mWorkers;
    };
} // namespace

// Models load on worker threads while the renderer keeps presenting. GPU test:
// needs a Vulkan ICD (-DFREYA_BUILD_GPU_TESTS=ON).
TEST(MeshPoolConcurrency, WorkersCreateMeshesWhileFramesArePresented)
{
    gError.clear();
    gFramesWhileLoading = 0;
    gFinished           = false;

    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions([](fra::EngineOptionsBuilder& o) {
                            o.SetShaderRoot(FREYA_SHADER_ROOT);
                            FreyaGpuTests::ApplyTestUpscaler(o);
                            o.SetTitle("MeshPoolConcurrency")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false);
                        });
                    })
                .Build<MeshPoolConcurrencyApp>();

        app->Run();
    }
    catch (const std::exception& ex)
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << ex.what();
        return;
    }

    ASSERT_TRUE(gFinished);
    EXPECT_EQ(gError, "");
    EXPECT_GT(gFramesWhileLoading, 0u);
}
