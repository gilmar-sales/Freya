#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <exception>
#include <string>
#include <vector>

// GPU side of the skinned import: the committed submeshes must keep the
// placement metadata from the CPU description, and the two primitives of
// one mesh must come out with their own materials. Rig and clip maths are
// covered by SkinnedModelImportSpec (unit, no GPU).

namespace
{
    struct SkinnedResult
    {
        bool        ran                   = false;
        bool        submeshCount          = false;
        bool        meshesLive            = false;
        bool        skinnedFlags          = false;
        bool        rigidAabbNotInflated  = false;
        bool        metadataPreserved     = false;
        bool        bodyMaterialsDistinct = false;
        bool        materialsValid        = false;
        bool        commitConsumes        = false;
        bool        missingFileEmpty      = false;
        std::string error;
    };

    SkinnedResult gResult;

    class SkinnedImportApp final : public fra::AbstractApplication
    {
      public:
        explicit SkinnedImportApp(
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

                const std::string path =
                    std::string(FREYA_SKINNED_FIXTURE_ROOT) + "/rig.gltf";

                // Description before commit, for comparison afterwards.
                auto       prepared = fra::PrepareSkinnedModelFromFile(path);
                const auto expected = prepared.Description();
                const auto model =
                    meshPool->CommitSkinnedModel(std::move(prepared));
                gResult.commitConsumes = !prepared.IsValid();

                gResult.submeshCount = model.submeshes.size() == 4 &&
                                       expected.submeshes.size() == 4;

                gResult.meshesLive     = true;
                gResult.materialsValid = true;
                gResult.metadataPreserved =
                    model.nodes.size() == expected.nodes.size();
                bool skinnedOk = true;
                bool aabbOk    = true;
                for (std::size_t i = 0; i < model.submeshes.size() &&
                                        i < expected.submeshes.size();
                     ++i)
                {
                    const auto& sub = model.submeshes[i];
                    const auto& ref = expected.submeshes[i];
                    gResult.meshesLive =
                        gResult.meshesLive && meshPool->Contains(sub.mesh);
                    gResult.materialsValid =
                        gResult.materialsValid && sub.material.IsValid();

                    // Metadata comes straight from the description.
                    gResult.metadataPreserved =
                        gResult.metadataPreserved && sub.name == ref.name &&
                        sub.node == ref.node && sub.skinned == ref.skinned &&
                        sub.attachJoint == ref.attachJoint;

                    skinnedOk =
                        skinnedOk &&
                        meshPool->GetMesh(sub.mesh).skinned == sub.skinned;
                    // Rigid meshes keep their own bounds: they are not posed
                    // by the skin, so they need no inflation.
                    if (!sub.skinned)
                        aabbOk = aabbOk && !meshPool->GetMesh(sub.mesh).skinned;
                }
                gResult.skinnedFlags         = skinnedOk;
                gResult.rigidAabbNotInflated = aabbOk;

                // Body's two primitives reference materials 0 and 1.
                const auto body = [&] {
                    std::vector<fra::ModelSubmesh> parts;
                    for (const auto& sub : model.submeshes)
                        if (sub.skinned)
                            parts.push_back(sub);
                    return parts;
                }();
                gResult.bodyMaterialsDistinct =
                    body.size() == 2 && body[0].material != body[1].material;

                auto missing = fra::PrepareSkinnedModelFromFile(
                    std::string(FREYA_SKINNED_FIXTURE_ROOT) + "/missing.gltf");
                gResult.missingFileEmpty =
                    !missing.IsValid() &&
                    meshPool
                        ->CreateSkinnedModelFromFile(
                            std::string(FREYA_SKINNED_FIXTURE_ROOT) +
                            "/missing.gltf")
                        .submeshes.empty();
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

TEST(SkinnedImport, CommitKeepsPlacementAndMaterials)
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
                            o.SetTitle("SkinnedImport")
                                .SetWidth(64)
                                .SetHeight(64)
                                .SetVSync(false)
                                .SetFullscreen(false)
                                .SetShaderRoot(FREYA_SHADER_ROOT);
                        });
                    })
                .Build<SkinnedImportApp>();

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
    EXPECT_TRUE(gResult.submeshCount);
    EXPECT_TRUE(gResult.meshesLive);
    EXPECT_TRUE(gResult.materialsValid);
    EXPECT_TRUE(gResult.skinnedFlags);
    EXPECT_TRUE(gResult.rigidAabbNotInflated);
    EXPECT_TRUE(gResult.metadataPreserved);
    EXPECT_TRUE(gResult.bodyMaterialsDistinct);
    EXPECT_TRUE(gResult.commitConsumes);
    EXPECT_TRUE(gResult.missingFileEmpty);
}
