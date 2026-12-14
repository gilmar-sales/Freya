#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    std::vector<std::byte> gSaved;
    std::string            gError;

    class PipelineCacheApp final : public fra::AbstractApplication
    {
      public:
        explicit PipelineCacheApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            // Pipelines are built before StartUp, so the cache holds them.
            gSaved = SavePipelineCache();
            mDone  = true;
        }

        void Update() override
        {
            if (mDone && mWindow)
                mWindow->Close();
        }

      private:
        bool mDone = false;
    };

    // Runs one app session with the given seed (empty = no seed) and
    // returns the cache it saved at startup. Returns false when Vulkan is
    // unavailable.
    bool RunSession(const std::vector<std::byte>& seed,
                    std::vector<std::byte>&       saved)
    {
        gSaved = {};
        gError.clear();
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [&seed](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [&seed](fra::EngineOptionsBuilder& o) {
                                    FreyaGpuTests::ApplyTestUpscaler(o);
                                    o.SetTitle("PipelineCache")
                                        .SetWidth(64)
                                        .SetHeight(64)
                                        .SetVSync(false)
                                        .SetFullscreen(false)
                                        .SetShaderRoot(FREYA_SHADER_ROOT);
                                    if (!seed.empty())
                                        o.SetPipelineCacheData(seed);
                                });
                        })
                    .Build<PipelineCacheApp>();
            app->Run();
        }
        catch (const std::exception& ex)
        {
            gError = ex.what();
            return false;
        }
        saved = gSaved;
        return true;
    }

    std::vector<std::byte> header(const std::vector<std::byte>& blob)
    {
        return { blob.begin(), blob.begin() + 32 };
    }
} // namespace

TEST(PipelineCache, SavedBlobSeedsNextRunAndGarbageIsDiscarded)
{
    std::vector<std::byte> first;
    if (!RunSession({}, first))
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << gError;
        return;
    }
    ASSERT_GE(first.size(), 32u) << "cache blob has no header";

    std::vector<std::byte> second;
    ASSERT_TRUE(RunSession(first, second)) << gError;
    ASSERT_GE(second.size(), 32u);
    EXPECT_EQ(header(second), header(first));

    // Wrong-size and wrong-header data must not break device creation.
    const std::vector<std::byte> garbage(64, std::byte { 0x7F });
    std::vector<std::byte>       third;
    ASSERT_TRUE(RunSession(garbage, third)) << gError;
    ASSERT_GE(third.size(), 32u);
    EXPECT_EQ(header(third), header(first));
}
