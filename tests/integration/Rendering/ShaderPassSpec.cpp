#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t kSize = 64;

    struct PlaneParams
    {
        fra::Vec3  color;
        fra::Tex2D tex;
        float      height = 0.0f;
    };

    struct WaveParams
    {
        float amplitude = 0.0f;
    };

    struct WaveSample
    {
        float     height;
        fra::Vec3 point;
    };

    static_assert(sizeof(WaveSample) == 16);

    using Query = fra::ComputeQuery<fra::Vec2, WaveSample, WaveParams>;

    std::string Fixture(const char* name)
    {
        return std::string(FREYA_PASS_FIXTURE_ROOT) + "/" + name;
    }

    struct Pixel
    {
        int r = -1;
        int g = -1;
        int b = -1;
    };

    struct Results
    {
        std::string error;
        Pixel       hiddenCenter;   // grid plane behind the quad
        Pixel       hiddenCorner;   // the same plane where nothing covers it
        Pixel       front;          // grid plane in front of the quad
        Pixel       filled;         // fullscreen pass, no depth test
        Pixel       swizzledCenter; // readsScene, where there is geometry
        Pixel       swizzledCorner; // readsScene, sky
        Pixel       disabled;
        std::vector<Query::Result> queries;
        std::uint32_t              latency         = 0;
        unsigned                   framesToResult  = 0;
        bool                       tooManyRejected = false;
        bool                       badDescRejected = false;
    };

    Results* gResults = nullptr;

    /// A white quad in the middle of the view, lit by ambient, over an empty
    /// background.
    class PassApp final : public fra::AbstractApplication
    {
      public:
        explicit PassApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto root      = GetRootServiceProvider();
            const auto meshes    = root->GetService<fra::MeshPool>();
            const auto materials = root->GetService<fra::MaterialPool>();

            const fra::Vec3 corners[4] = {
                { -1.f, -1.f, 0.f },
                { 1.f, -1.f, 0.f },
                { 1.f, 1.f, 0.f },
                { -1.f, 1.f, 0.f },
            };
            std::vector<fra::Vertex> vertices(4);
            for (int i = 0; i < 4; ++i)
            {
                vertices[i].position = corners[i];
                vertices[i].color    = fra::Vec3(1.0f);
                vertices[i].normal   = fra::Vec3(0.0f, 0.0f, 1.0f);
                vertices[i].tangent  = fra::Vec3(1.0f, 0.0f, 0.0f);
            }
            fra::Scene::Instance quad {};
            quad.mesh = meshes->CreateMesh(
                vertices, { 0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2 });
            quad.material  = fra::MaterialBuilder(materials)
                                 .SetAlbedoFactor({ 1.f, 1.f, 1.f, 1.f })
                                 .Build();
            quad.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            quad.entityId  = 1;
            mScene.Add(quad);

            if (!fra::Advanced(*mRenderer).SetViewportTarget(kSize, kSize))
                gResults->error = "Failed to set the viewport target";

            gResults->badDescRejected = !mRenderer->CreatePass<PlaneParams>({
                .fragment = Fixture("color.frag"),
                .geometry = fra::VertexCount {},
            });

            mFill    = mRenderer->CreatePass<PlaneParams>({
                .fragment = Fixture("color.frag"),
                .stage    = fra::PassStage::AfterTransparency,
            });
            mPlane   = mRenderer->CreatePass<PlaneParams>({
                .vertex         = Fixture("plane.vert"),
                .fragment       = Fixture("plane.frag"),
                .geometry       = fra::CameraGrid { .spacing = 0.25f,
                                                    .extent  = 8.0f,
                                                    .cells   = 64 },
                .depth          = fra::PassDepth::TestWrite,
                .writesVelocity = true,
            });
            mSwizzle = mRenderer->CreatePass({
                .fragment   = Fixture("swizzle.frag"),
                .stage      = fra::PassStage::AfterTransparency,
                .readsScene = true,
            });
            mQuery = mRenderer->CreateQuery<fra::Vec2, WaveSample, WaveParams>(
                { .shader = Fixture("wave.comp"), .capacity = 100 });
            if (!mFill || !mPlane || !mSwizzle || !mQuery)
            {
                gResults->error = "Failed to create a pass or query";
                return;
            }
            mFill->params.color      = fra::Vec3(1.0f, 0.0f, 0.0f);
            mPlane->params.color     = fra::Vec3(0.0f, 1.0f, 0.0f);
            mPlane->params.height    = -1.0f;
            mQuery->params.amplitude = 2.0f;
            mFill->SetEnabled(false);
            mSwizzle->SetEnabled(false);
            gResults->latency = mQuery->LatencyFrames();

            std::vector<fra::Vec2> tooMany(101);
            gResults->tooManyRejected = !mQuery->Request(tooMany, 0.0f);
        }

        void Update() override
        {
            auto advanced = fra::Advanced(*mRenderer);
            if (!gResults->error.empty())
            {
                mWindow->Close();
                return;
            }

            fra::ViewportCapture image;
            if (advanced.TryConsumeViewportCapture(image))
            {
                const auto read = [&](const std::uint32_t x,
                                      const std::uint32_t y) {
                    const auto at = (std::size_t { y } * image.width + x) * 4;
                    return Pixel { image.rgba[at], image.rgba[at + 1],
                                   image.rgba[at + 2] };
                };
                const auto center = read(image.width / 2, image.height / 2);
                const auto corner = read(2, 2);
                switch (mStep++)
                {
                    case 0:
                        gResults->hiddenCenter = center;
                        gResults->hiddenCorner = corner;
                        mPlane->params.height  = 1.0f; // in front of the quad
                        // Pipelines and targets are recreated (resize and
                        // hot reload take this path).
                        mRenderer->RebuildSwapChain();
                        break;
                    case 1:
                        gResults->front = center;
                        mPlane->SetEnabled(false);
                        mFill->SetEnabled(true);
                        break;
                    case 2:
                        gResults->filled = center;
                        mSwizzle->SetEnabled(true);
                        break;
                    case 3:
                        gResults->swizzledCenter = center;
                        gResults->swizzledCorner = corner;
                        mFill->SetEnabled(false);
                        mSwizzle->SetEnabled(false);
                        break;
                    case 4:
                        gResults->disabled = corner;
                        break;
                }
                mStepFrame = mFrames;
            }

            // Enough frames for every slot to see the change.
            if (mStep < 5 && mFrames == mStepFrame + 6)
                (void) advanced.RequestViewportCapture();

            if (const auto* result = mQuery->Latest();
                result && (gResults->queries.empty() ||
                           gResults->queries.back().time != result->time))
            {
                if (gResults->queries.empty())
                    gResults->framesToResult = mFrames;
                gResults->queries.push_back(*result);
            }

            const std::array<fra::Vec2, 3> points { fra::Vec2(0.0f, 0.0f),
                                                    fra::Vec2(1.0f, 2.0f),
                                                    fra::Vec2(-3.0f, 0.5f) };
            (void) mQuery->Request(points, static_cast<float>(mFrames));

            if (++mFrames > 200 || (mStep == 5 && gResults->queries.size() > 8))
            {
                mWindow->Close();
                return;
            }

            mRenderer->UpdateCamera(fra::Vec3(0.0f, 0.0f, 5.0f),
                                    fra::Vec3(0.0f), fra::Vec3(0.f, 1.f, 0.f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame([] {});
        }

      private:
        fra::Scene                             mScene;
        skr::Arc<fra::ShaderPass<PlaneParams>> mFill;
        skr::Arc<fra::ShaderPass<PlaneParams>> mPlane;
        skr::Arc<fra::ShaderPass<>>            mSwizzle;
        skr::Arc<Query>                        mQuery;
        unsigned                               mFrames    = 0;
        unsigned                               mStep      = 0;
        unsigned                               mStepFrame = 0;
    };

    Results RunPassApp(const bool reverseZ)
    {
        Results results;
        gResults = &results;
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [reverseZ](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [reverseZ](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    options.SetTitle("Freya shader pass")
                                        .SetWidth(128)
                                        .SetHeight(128)
                                        .SetVSync(false)
                                        .SetFullscreen(false)
                                        .WithReverseZ(reverseZ)
                                        .SetClearColor(
                                            fra::Vec4(0.f, 0.f, 0.f, 1.f))
                                        .SetIblIntensity(0.0f)
                                        .SetAmbient(fra::Vec3(1.0f), 0.3f);
                                });
                        })
                    .Build<PassApp>();
            app->Run();
        }
        catch (const std::exception& error)
        {
            results.error = error.what();
        }
        gResults = nullptr;
        return results;
    }
} // namespace

class ShaderPassTest : public ::testing::TestWithParam<bool>
{
};

TEST_P(ShaderPassTest, DrawsWithDepthReadsSceneAndAnswersQueries)
{
    const auto r = RunPassApp(GetParam());
    ASSERT_TRUE(r.error.empty()) << r.error;
    EXPECT_TRUE(r.badDescRejected);
    EXPECT_TRUE(r.tooManyRejected);

    // Behind the quad the green grid only shows around it.
    EXPECT_LT(r.hiddenCenter.g - r.hiddenCenter.r, 30);
    EXPECT_GT(r.hiddenCorner.g, 200);
    EXPECT_LT(r.hiddenCorner.r, 30);
    // In front of the quad it covers it.
    EXPECT_GT(r.front.g, 200);
    EXPECT_LT(r.front.r, 30);
    EXPECT_GT(r.filled.r, 200);
    EXPECT_LT(r.filled.g, 30);
    // readsScene rotates the red fill to green, only over geometry.
    EXPECT_GT(r.swizzledCenter.g, 200);
    EXPECT_LT(r.swizzledCenter.r, 30);
    EXPECT_GT(r.swizzledCorner.r, 200);
    EXPECT_LT(r.disabled.r, 30);

    ASSERT_GT(r.queries.size(), 8u);
    EXPECT_EQ(r.latency, 3u);
    // Read before BeginFrame, so one Update after the delivering one.
    EXPECT_EQ(r.framesToResult, r.latency + 1);
    for (const auto& result : r.queries)
    {
        ASSERT_EQ(result.inputs.size(), 3u);
        ASSERT_EQ(result.outputs.size(), 3u);
        for (std::size_t i = 0; i < 3; ++i)
        {
            const auto  in = result.inputs[i];
            const float h  = 2.0f * std::sin(in.x + result.time) + in.y;
            EXPECT_NEAR(result.outputs[i].height, h, 1e-3f);
            EXPECT_EQ(result.outputs[i].point.x, in.x);
            EXPECT_EQ(result.outputs[i].point.z, in.y);
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Depth, ShaderPassTest, ::testing::Bool());
