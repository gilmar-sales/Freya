#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <span>
#include <string>
#include <vector>

namespace
{
    struct ImportResult
    {
        bool        ran                 = false;
        bool        prepared            = false;
        bool        submeshCountMatches = false;
        bool        committed           = false;
        bool        meshLive            = false;
        bool        garbageRejected     = false;
        bool        garbageCreateEmpty  = false;
        std::string error;
    };

    ImportResult gResult;

    void appendU32(std::vector<std::byte>& out, const std::uint32_t value)
    {
        for (int i = 0; i < 4; ++i)
            out.push_back(static_cast<std::byte>((value >> (8 * i)) & 0xFF));
    }

    // Minimal GLB: one triangle in a BIN chunk, no textures or materials.
    std::vector<std::byte> makeTriangleGlb()
    {
        std::string json =
            R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
            R"("nodes":[{"mesh":0}],)"
            R"("meshes":[{"primitives":[{"attributes":{"POSITION":0}}]}],)"
            R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,)"
            R"("type":"VEC3","min":[0,0,0],"max":[1,1,0]}],)"
            R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36}],)"
            R"("buffers":[{"byteLength":36}]})";
        while (json.size() % 4 != 0)
            json.push_back(' ');

        const float positions[9] = {
            0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f
        };
        std::vector<std::byte> bin(sizeof(positions));
        std::memcpy(bin.data(), positions, sizeof(positions));

        std::vector<std::byte> out;
        const auto total = 12u + 8u + static_cast<std::uint32_t>(json.size()) +
                           8u + static_cast<std::uint32_t>(bin.size());
        appendU32(out, 0x46546C67u); // "glTF"
        appendU32(out, 2u);
        appendU32(out, total);
        appendU32(out, static_cast<std::uint32_t>(json.size()));
        appendU32(out, 0x4E4F534Au); // "JSON"
        for (const char c : json)
            out.push_back(static_cast<std::byte>(c));
        appendU32(out, static_cast<std::uint32_t>(bin.size()));
        appendU32(out, 0x004E4942u); // "BIN\0"
        out.insert(out.end(), bin.begin(), bin.end());
        return out;
    }

    class ModelImportApp final : public fra::AbstractApplication
    {
      public:
        explicit ModelImportApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            try
            {
                gResult.ran = true;
                auto meshPool =
                    GetRootServiceProvider()->GetService<fra::MeshPool>();

                const auto glb  = makeTriangleGlb();
                const auto span = std::span<const std::byte>(glb);

                auto model = meshPool->PrepareModelFromMemory(span, "glb");
                gResult.prepared            = model.IsValid();
                gResult.submeshCountMatches = model.SubmeshCount() == 1;

                const auto submeshes = meshPool->CommitModel(std::move(model));
                gResult.committed    = submeshes.size() == 1;
                gResult.meshLive =
                    !submeshes.empty() && meshPool->Contains(submeshes[0].mesh);
                gResult.committed = gResult.committed && !model.IsValid();

                const std::vector<std::byte> garbage(64, std::byte { 0x5A });
                auto bad = meshPool->PrepareModelFromMemory(
                    std::span<const std::byte>(garbage), "glb");
                gResult.garbageRejected = !bad.IsValid();
                gResult.garbageCreateEmpty =
                    meshPool
                        ->CreateModelFromMemory(
                            std::span<const std::byte>(garbage), "glb")
                        .empty();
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

TEST(ModelImport, PrepareCommitAndRejectGarbageFromMemory)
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
                            o.SetTitle("ModelImport")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false)
                                .SetShaderRoot(FREYA_SHADER_ROOT);
                        });
                    })
                .Build<ModelImportApp>();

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
    EXPECT_TRUE(gResult.prepared);
    EXPECT_TRUE(gResult.submeshCountMatches);
    EXPECT_TRUE(gResult.committed);
    EXPECT_TRUE(gResult.meshLive);
    EXPECT_TRUE(gResult.garbageRejected);
    EXPECT_TRUE(gResult.garbageCreateEmpty);
}
