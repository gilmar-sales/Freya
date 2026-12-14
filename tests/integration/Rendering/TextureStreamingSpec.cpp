#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace
{
    struct StreamingResult
    {
        bool        ran                   = false;
        bool        bcSupported           = false;
        bool        bcCreated             = false;
        bool        outOfOrder            = false;
        bool        wrongSizeRejected     = false;
        bool        memoryTextureRejected = false;
        bool        r8Created             = false;
        bool        r8Levels              = false;
        bool        asyncBadSizeFailed    = false;
        bool        asyncAllReady         = false;
        bool        threadedAllReady      = false;
        std::string error;
    };

    StreamingResult gResult;

    class TextureStreamingApp final : public fra::AbstractApplication
    {
      public:
        explicit TextureStreamingApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            try
            {
                auto texturePool =
                    GetRootServiceProvider()->GetService<fra::TexturePool>();

                // BC7: 8x8 base, 2 levels. 8x8 = 4 blocks (64 B), 4x4 = 1 block
                // (16 B). Zero blocks are valid BC7 data for this check.
                gResult.bcSupported =
                    texturePool->SupportsFormat(fra::TextureFormat::Bc7Unorm);
                const auto bc = texturePool->CreateTexture(
                    fra::TextureFormat::Bc7Unorm, 8, 8, 2);
                gResult.bcCreated = bc.has_value();
                if (bc)
                {
                    const std::vector<std::uint8_t> mip1(16, 0);
                    const std::vector<std::uint8_t> mip0(64, 0);
                    // Out of order: smallest level first.
                    gResult.outOfOrder =
                        texturePool->UploadMip(
                            *bc, 1, mip1.data(), mip1.size()) &&
                        texturePool->UploadMip(
                            *bc, 0, mip0.data(), mip0.size());
                    gResult.wrongSizeRejected = !texturePool->UploadMip(
                        *bc, 0, mip1.data(), mip1.size());
                    gResult.wrongSizeRejected =
                        gResult.wrongSizeRejected &&
                        !texturePool->UploadMip(
                            *bc, 2, mip1.data(), mip1.size());
                    texturePool->Destroy(*bc);
                }

                // A texture from memory is not streamed.
                std::vector<std::uint8_t> pixels(4 * 4 * 4, 255);
                const auto plain = texturePool->CreateTextureFromMemory(
                    pixels.data(), 4, 4, 4);
                gResult.memoryTextureRejected = !texturePool->UploadMip(
                    plain, 0, pixels.data(), pixels.size());
                texturePool->Destroy(plain);

                // R8: 4x4 base, full chain of 3 levels: 16 B, 4 B, 1 B.
                const auto r8 = texturePool->CreateTexture(
                    fra::TextureFormat::R8Unorm, 4, 4, 3);
                gResult.r8Created = r8.has_value();
                if (r8)
                {
                    const std::vector<std::uint8_t> l0(16, 1);
                    const std::vector<std::uint8_t> l1(4, 2);
                    const std::vector<std::uint8_t> l2(1, 3);
                    gResult.r8Levels =
                        texturePool->UploadMip(*r8, 2, l2.data(), l2.size()) &&
                        texturePool->UploadMip(*r8, 0, l0.data(), l0.size()) &&
                        texturePool->UploadMip(*r8, 1, l1.data(), l1.size());
                    texturePool->Destroy(*r8);
                }
                // Async: start three levels without waiting, then wait.
                const auto async = texturePool->CreateTexture(
                    fra::TextureFormat::R8Unorm, 4, 4, 3);
                if (async)
                {
                    const std::vector<std::uint8_t> l0(16, 7);
                    const std::vector<std::uint8_t> l1(4, 8);
                    const std::vector<std::uint8_t> l2(1, 9);
                    const auto t0 = texturePool->UploadMipAsync(
                        *async, 0, l0.data(), l0.size());
                    const auto t1 = texturePool->UploadMipAsync(
                        *async, 1, l1.data(), l1.size());
                    const auto t2 = texturePool->UploadMipAsync(
                        *async, 2, l2.data(), l2.size());
                    const std::vector<std::uint8_t> wrong(3, 0);
                    gResult.asyncBadSizeFailed =
                        texturePool
                            ->UploadMipAsync(*async, 0, wrong.data(),
                                             wrong.size())
                            .Status() == fra::UploadStatus::Failed;
                    t0.Wait();
                    t1.Wait();
                    t2.Wait();
                    gResult.asyncAllReady =
                        t0.Status() == fra::UploadStatus::Ready &&
                        t1.Status() == fra::UploadStatus::Ready &&
                        t2.Status() == fra::UploadStatus::Ready;
                    texturePool->Destroy(*async);
                }

                // Threads upload into their own textures at the same time.
                constexpr int            kThreads = 4;
                std::vector<std::thread> workers;
                std::atomic<int>         ready { 0 };
                for (int t = 0; t < kThreads; ++t)
                {
                    workers.emplace_back([&, t] {
                        const auto tex = texturePool->CreateTexture(
                            fra::TextureFormat::R8Unorm, 4, 4, 1);
                        if (!tex)
                            return;
                        std::vector<fra::UploadTicket> tickets;
                        for (int n = 0; n < 8; ++n)
                        {
                            const std::vector<std::uint8_t> level(
                                16, static_cast<std::uint8_t>(t * 8 + n));
                            tickets.push_back(texturePool->UploadMipAsync(
                                *tex, 0, level.data(), level.size()));
                        }
                        bool all = true;
                        for (const auto& ticket : tickets)
                        {
                            ticket.Wait();
                            all = all &&
                                  ticket.Status() == fra::UploadStatus::Ready;
                        }
                        if (all)
                            ++ready;
                        texturePool->Destroy(*tex);
                    });
                }
                for (auto& w : workers)
                    w.join();
                gResult.threadedAllReady = ready.load() == kThreads;

                gResult.ran = true;
            }
            catch (const std::exception& ex)
            {
                gResult.error = ex.what();
            }
            mDone = true;
        }

        void Update() override
        {
            if (mDone && mWindow)
                mWindow->Close();
        }

      private:
        bool mDone = false;
    };
} // namespace

TEST(TextureStreaming, CompressedAndPlanarLevelsUploadInAnyOrder)
{
    gResult = {};

    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions([](fra::WindowOptionsBuilder& o) {
                            FreyaGpuTests::ApplyTestUpscaler(o);
                            o.SetTitle("TextureStreaming")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false)
                                .SetShaderRoot(FREYA_SHADER_ROOT);
                        });
                    })
                .Build<TextureStreamingApp>();

        app->Run();
    }
    catch (const std::exception& ex)
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << ex.what();
        return;
    }

    if (!gResult.error.empty())
    {
        if (gResult.error.find("Vulkan") != std::string::npos)
        {
            GTEST_SKIP() << "Vulkan/Freya init failed: " << gResult.error;
            return;
        }
        FAIL() << gResult.error;
    }
    ASSERT_TRUE(gResult.ran);

    EXPECT_EQ(gResult.bcSupported, gResult.bcCreated);
    if (!gResult.bcCreated)
        GTEST_SKIP() << "device cannot sample BC7 (textureCompressionBC off)";

    EXPECT_TRUE(gResult.outOfOrder);
    EXPECT_TRUE(gResult.wrongSizeRejected);
    EXPECT_TRUE(gResult.memoryTextureRejected);
    EXPECT_TRUE(gResult.r8Created);
    EXPECT_TRUE(gResult.r8Levels);
    EXPECT_TRUE(gResult.asyncBadSizeFailed);
    EXPECT_TRUE(gResult.asyncAllReady);
    EXPECT_TRUE(gResult.threadedAllReady);
}
