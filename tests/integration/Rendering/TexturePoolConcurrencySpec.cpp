#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <exception>
#include <string>
#include <thread>
#include <vector>

namespace
{
    constexpr std::uint32_t kThreads         = 4;
    constexpr std::uint32_t kTexturesPerLoop = 16;
    constexpr std::uint32_t kLoops           = 8;

    std::string gRunError;
    bool        gAllOk = false;

    class TexturePoolConcurrencyApp final : public fra::AbstractApplication
    {
      public:
        explicit TexturePoolConcurrencyApp(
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
                if (!texturePool)
                {
                    gRunError = "missing TexturePool service";
                    mDone     = true;
                    return;
                }

                // 4x4 RGBA, one pixel per thread so content is distinct.
                std::vector<std::uint8_t> pixels(4 * 4 * 4, 0);

                std::atomic<std::uint32_t> failures { 0 };
                std::atomic<std::uint32_t> created { 0 };

                std::vector<std::thread> workers;
                for (std::uint32_t t = 0; t < kThreads; ++t)
                {
                    workers.emplace_back([&, t] {
                        try
                        {
                            for (std::uint32_t loop = 0; loop < kLoops; ++loop)
                            {
                                std::vector<fra::TextureHandle> live;
                                for (std::uint32_t n = 0; n < kTexturesPerLoop;
                                     ++n)
                                {
                                    pixels[0] = static_cast<std::uint8_t>(t);
                                    pixels[1] = static_cast<std::uint8_t>(n);
                                    const auto h =
                                        texturePool->CreateTextureFromMemory(
                                            pixels.data(),
                                            4,
                                            4,
                                            4);
                                    if (!h.IsValid() ||
                                        !texturePool->Contains(h))
                                    {
                                        ++failures;
                                        continue;
                                    }
                                    ++created;
                                    live.push_back(h);
                                }

                                // Destroy every other texture immediately,
                                // keep the rest alive across other threads'
                                // uploads.
                                for (std::size_t k = 0; k < live.size(); ++k)
                                {
                                    if (k % 2 == 0)
                                        texturePool->Destroy(live[k]);
                                }
                                for (std::size_t k = 0; k < live.size(); ++k)
                                {
                                    if (k % 2 == 1)
                                        texturePool->Destroy(live[k]);
                                }

                                for (const auto& h : live)
                                {
                                    if (texturePool->Contains(h))
                                        ++failures;
                                }
                            }
                        }
                        catch (const std::exception&)
                        {
                            ++failures;
                        }
                    });
                }

                for (auto& w : workers)
                    w.join();

                const auto expected = kThreads * kLoops * kTexturesPerLoop;
                if (failures.load() != 0)
                {
                    gRunError = "concurrent texture operations failed: " +
                                std::to_string(failures.load());
                    gAllOk    = false;
                }
                else if (created.load() != expected)
                {
                    gRunError = "created " + std::to_string(created.load()) +
                                " of " + std::to_string(expected);
                    gAllOk    = false;
                }
                else
                {
                    gAllOk = true;
                }
            }
            catch (const std::exception& ex)
            {
                gRunError = ex.what();
                gAllOk    = false;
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

// Runs the concurrent create/destroy loop several times to shake out races
// in the upload path and the texture table. GPU test: needs a Vulkan ICD and
// is opt-in (-DFREYA_BUILD_GPU_TESTS=ON).
TEST(TexturePoolConcurrency, ConcurrentCreateAndDestroyKeepsTableConsistent)
{
    for (int round = 0; round < 3; ++round)
    {
        gRunError.clear();
        gAllOk = false;

        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [](fra::FreyaExtension freya) {
                            freya.WithOptions([](fra::WindowOptionsBuilder& o) {
                                FreyaGpuTests::ApplyTestUpscaler(o);
                                o.SetTitle("TexturePoolConcurrency")
                                    .SetWidth(64)
                                    .SetHeight(64)
                                    .SetVSync(false)
                                    .SetFullscreen(false)
                                    .SetShaderRoot(FREYA_SHADER_ROOT);
                            });
                        })
                    .Build<TexturePoolConcurrencyApp>();

            app->Run();
        }
        catch (const std::exception& ex)
        {
            GTEST_SKIP() << "Vulkan/Freya init failed: " << ex.what();
            return;
        }

        if (!gAllOk)
        {
            if (gRunError.find("Vulkan") != std::string::npos ||
                gRunError.find("SDL") != std::string::npos)
            {
                GTEST_SKIP() << "Vulkan/Freya init failed: " << gRunError;
                return;
            }
            FAIL() << "round " << round << ": " << gRunError;
        }
    }
    EXPECT_TRUE(gAllOk);
}

namespace
{
    // Ids start at 0 and map to heap index id + 2, so the bindless heap holds
    // kMaxBindlessTextures - 2 textures before it is exhausted.
    constexpr std::uint32_t kExpectedCapacity = 1024 - 2;

    std::uint32_t gCreated = 0;
    std::string   gExhaustError;

    class TexturePoolExhaustionApp final : public fra::AbstractApplication
    {
      public:
        explicit TexturePoolExhaustionApp(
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
                std::vector<std::uint8_t> pixels(4 * 4 * 4, 255);

                // Expect a std::runtime_error once the heap is full.
                for (;;)
                {
                    texturePool
                        ->CreateTextureFromMemory(pixels.data(), 4, 4, 4);
                    ++gCreated;
                    if (gCreated > kExpectedCapacity + 8)
                        break;
                }
            }
            catch (const std::exception& ex)
            {
                gExhaustError = ex.what();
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

// Filling the bindless heap must fail with an explicit error at capacity,
// not silently return a handle whose descriptor write was dropped.
TEST(TexturePoolConcurrency, BindlessHeapExhaustionIsAnExplicitError)
{
    gCreated = 0;
    gExhaustError.clear();

    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions([](fra::WindowOptionsBuilder& o) {
                            FreyaGpuTests::ApplyTestUpscaler(o);
                            o.SetTitle("TexturePoolExhaustion")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false)
                                .SetShaderRoot(FREYA_SHADER_ROOT);
                        });
                    })
                .Build<TexturePoolExhaustionApp>();

        app->Run();
    }
    catch (const std::exception& ex)
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << ex.what();
        return;
    }

    if (gExhaustError.find("Vulkan") != std::string::npos)
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << gExhaustError;
        return;
    }
    EXPECT_NE(gExhaustError.find("bindless texture heap exhausted"),
              std::string::npos)
        << "no exhaustion error; created " << gCreated;
    EXPECT_EQ(gCreated, kExpectedCapacity);
}

namespace
{
    bool        gNameRoundTrip = false;
    std::string gNameError;

    class AssetDebugNameApp final : public fra::AbstractApplication
    {
      public:
        explicit AssetDebugNameApp(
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
                auto materialPool =
                    GetRootServiceProvider()->GetService<fra::MaterialPool>();

                std::vector<std::uint8_t> pixels(4 * 4 * 4, 128);
                const auto tex = texturePool->CreateTextureFromMemory(
                    pixels.data(),
                    4,
                    4,
                    4);

                // With validation off these are no-ops; they must not fail.
                texturePool->SetDebugName(tex, "probe texture");
                texturePool->SetDebugName(tex, "");
                texturePool->SetDebugName(fra::TextureHandle {}, "null");

                const auto mat = fra::MaterialBuilder(materialPool).Build();
                materialPool->SetDebugName(mat, "probe material");
                materialPool->SetDebugName(fra::MaterialHandle {}, "null");

                gNameRoundTrip =
                    texturePool->Contains(tex) && materialPool->Contains(mat);
                texturePool->Destroy(tex);
                materialPool->Destroy(mat);
            }
            catch (const std::exception& ex)
            {
                gNameError = ex.what();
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

// Naming must be safe whether or not VK_EXT_debug_utils is loaded.
TEST(AssetDebugNames, NamingIsSafeWithoutDebugUtils)
{
    gNameRoundTrip = false;
    gNameError.clear();

    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions([](fra::WindowOptionsBuilder& o) {
                            FreyaGpuTests::ApplyTestUpscaler(o);
                            o.SetTitle("AssetDebugNames")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false)
                                .SetShaderRoot(FREYA_SHADER_ROOT);
                        });
                    })
                .Build<AssetDebugNameApp>();

        app->Run();
    }
    catch (const std::exception& ex)
    {
        GTEST_SKIP() << "Vulkan/Freya init failed: " << ex.what();
        return;
    }

    if (!gNameError.empty())
    {
        if (gNameError.find("Vulkan") != std::string::npos)
        {
            GTEST_SKIP() << "Vulkan/Freya init failed: " << gNameError;
            return;
        }
        FAIL() << gNameError;
    }
    EXPECT_TRUE(gNameRoundTrip);
}
