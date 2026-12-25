#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <numeric>
#include <string>
#include <vector>

namespace
{
    constexpr std::uint32_t kSize  = 64;
    constexpr std::uint32_t kCount = 100;

    std::string Fixture(const char* name)
    {
        return std::string(FREYA_COMPUTE_FIXTURE_ROOT) + "/" + name;
    }

    /// A shader writing @p value, edited while the application runs.
    void WriteShader(const std::filesystem::path& path,
                     const std::string&           value)
    {
        const auto before = std::filesystem::exists(path)
                                ? std::filesystem::last_write_time(path)
                                : std::filesystem::file_time_type {};
        std::ofstream(path) << std::format(
            "#version 460\n"
            "layout(local_size_x = 1) in;\n"
            "layout(set = 0, binding = 0) buffer Out {{ uint result; }};\n"
            "void main() {{ result = {}; }}\n",
            value);
        // The file clock may be too coarse to notice a quick rewrite.
        if (before != std::filesystem::file_time_type {})
            std::filesystem::last_write_time(
                path, before + std::chrono::seconds(2));
    }

    struct Color
    {
        fra::Vec4 value;
    };

    struct Results
    {
        std::string error;

        std::vector<std::uint32_t> first;
        std::vector<std::uint32_t> second;
        std::vector<std::uint32_t> scaled;
        std::vector<std::uint32_t> order;
        std::vector<std::uint32_t> uploaded;
        std::vector<std::uint32_t> indirect;
        std::vector<std::uint32_t> volume;
        std::vector<std::uint32_t> asyncValues;
        std::vector<Color>         sampled;
        std::vector<std::uint32_t> reloaded;
        std::vector<std::uint32_t> brokenEdit;

        std::uint64_t pipelines     = 0;
        unsigned      framesToAsync = 0;
        unsigned      rejected      = 0;
        int           materialRed   = -1;
        int           materialGreen = -1;
    };

    Results* gResults = nullptr;

    template <typename Fn>
    void ExpectInvalid(Fn&& fn)
    {
        try
        {
            fn();
        }
        catch (const std::logic_error&)
        {
            ++gResults->rejected;
        }
    }

    class ComputeApp final : public fra::AbstractApplication
    {
      public:
        explicit ComputeApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            mCompute = mRenderer->GetCompute();
            runOffscreen();
            startReload();
            buildScene();
        }

        void Update() override
        {
            auto advanced = fra::Advanced(*mRenderer);

            fra::ViewportCapture image;
            if (advanced.TryConsumeViewportCapture(image))
            {
                const auto at =
                    (std::size_t { image.height / 2 } * image.width +
                     image.width / 2) *
                    4;
                gResults->materialRed   = image.rgba[at];
                gResults->materialGreen = image.rgba[at + 1];
            }

            if (mFrames == 1)
                queueStages();
            if (mFrames == 6)
                (void) advanced.RequestViewportCapture();
            // Resize and shader reload take this path.
            if (mFrames == 8)
            {
                WriteShader(mReloadPath, "2");
                mRenderer->RebuildSwapChain();
                gResults->reloaded = runReload();

                WriteShader(mReloadPath, "not glsl");
                mRenderer->RebuildSwapChain();
                gResults->brokenEdit = runReload();
            }

            if (++mFrames > 16)
            {
                gResults->order     = mLog->Read();
                gResults->pipelines = mCompute->Stats().pipelinesCreated;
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
        void startReload()
        {
            mReloadPath = std::filesystem::temp_directory_path() /
                          "freya_compute_reload.comp";
            std::filesystem::remove(mReloadPath);
            WriteShader(mReloadPath, "1");

            mReload = mCompute->CreateShader(mReloadPath.string());
            mResult = mCompute->CreateBuffer<std::uint32_t>(1);
            mReload->Bind(0, mResult);
            (void) runReload();
        }

        std::vector<std::uint32_t> runReload()
        {
            mReload->Dispatch(1);
            return mResult->Read();
        }

        void runOffscreen()
        {
            auto fill   = mCompute->CreateShader(Fixture("fill.comp"));
            auto source = mCompute->CreateBuffer<std::uint32_t>(kCount);
            auto other  = mCompute->CreateBuffer<std::uint32_t>(kCount);

            // Each dispatch keeps the bindings it was recorded with.
            fill->Bind(0, source);
            fill->SetConstants(std::uint32_t { 10 });
            fill->DispatchThreads(kCount);
            fill->Bind(0, other);
            fill->SetConstants(std::uint32_t { 1000 });
            fill->DispatchThreads(kCount);

            auto scale    = mCompute->CreateShader(Fixture("scale.comp"));
            auto target   = mCompute->CreateBuffer<std::uint32_t>(kCount);
            auto settings = mCompute->CreateBuffer<std::uint32_t>(4);
            const std::vector<std::uint32_t> factor { 3, 0, 0, 0 };
            settings->Upload(factor);
            scale->Bind(0, source);
            scale->Bind(1, target);
            scale->Bind(2, settings);

            auto list = mCompute->Begin();
            list.DispatchThreads(scale, kCount);
            list.Submit();

            gResults->first  = source->Read();
            gResults->second = other->Read();
            gResults->scaled = target->Read();

            const std::vector<std::uint32_t> values { 7, 8, 9 };
            source->Upload(values, 2);
            gResults->uploaded = source->Read(1, 5);

            runIndirect();
            runImages();
            runErrors(fill, source);
        }

        void runIndirect()
        {
            auto args = mCompute->CreateRawBuffer(3 * sizeof(std::uint32_t));
            auto writeArgs = mCompute->CreateShader(Fixture("args.comp"));
            writeArgs->Bind(0, args);
            writeArgs->Dispatch(1);

            auto log    = mCompute->CreateBuffer<std::uint32_t>(8);
            auto append = mCompute->CreateShader(Fixture("append.comp"));
            const std::vector<std::uint32_t> zeros(8, 0);
            log->Upload(zeros);
            append->Bind(0, log);
            append->SetConstants(std::uint32_t { 5 });
            append->DispatchIndirect(args);
            gResults->indirect = log->Read();
        }

        void runImages()
        {
            auto image = mCompute->CreateImage2D(
                { kSize, kSize, fra::ComputeFormat::RGBA8 });
            auto paint = mCompute->CreateShader(Fixture("paint.comp"));
            paint->Bind(0, image);
            paint->SetConstants(fra::Vec4(0.0f, 1.0f, 0.0f, 1.0f));
            paint->DispatchThreads(kSize, kSize);

            auto sample = mCompute->CreateShader(Fixture("sample.comp"));
            auto result = mCompute->CreateBuffer<Color>(1);
            sample->Bind(0, image);
            sample->Bind(1, result);
            sample->Dispatch(1);
            gResults->sampled = result->Read();
            mImage            = image;

            auto volume = mCompute->CreateImage3D(
                { 8, 8, fra::ComputeFormat::R32Float }, 8);
            auto total = mCompute->CreateBuffer<std::uint32_t>(1);
            total->Upload(std::vector<std::uint32_t> { 0 });
            auto fillVolume = mCompute->CreateShader(Fixture("volume.comp"));
            fillVolume->Bind(0, volume);
            fillVolume->Bind(1, total);
            fillVolume->DispatchThreads(8, 8, 8);
            gResults->volume = total->Read();

            ExpectInvalid([&] { paint->Bind(0, volume); });
            ExpectInvalid([&] { (void) volume->AsTexture(); });
        }

        void runErrors(const skr::Arc<fra::ComputeShader>&                fill,
                       const skr::Arc<fra::ComputeBuffer<std::uint32_t>>& data)
        {
            ExpectInvalid([&] { fill->Bind(3, data); });
            ExpectInvalid([&] { fill->SetConstants(fra::Mat4(1.0f)); });
            ExpectInvalid([&] { fill->CreateBindings()->Dispatch(1); });
            ExpectInvalid([&] { fill->Dispatch(~0u); });
            ExpectInvalid([&] {
                (void) mCompute->CreateBuffer<std::uint32_t>(0);
            });
        }

        /// Queue the stages backwards: they must run in frame order.
        void queueStages()
        {
            using Stage = fra::ComputeStage;

            auto append = mCompute->CreateShader(Fixture("append.comp"));
            append->Bind(0, mLog);
            for (const auto stage :
                 { Stage::AfterRendering, Stage::BeforePostProcess,
                   Stage::AfterLighting, Stage::AfterDepth,
                   Stage::BeforeRendering })
            {
                append->SetConstants(static_cast<std::uint32_t>(stage));
                auto list = mCompute->Begin();
                list.Dispatch(append, 1);
                list.Submit(stage);
            }

            mLog->ReadAsync([this, queued = mFrames](const auto values) {
                gResults->asyncValues.assign(values.begin(), values.end());
                gResults->framesToAsync = mFrames - 1 - queued;
            });
        }

        void buildScene()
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
                                 .SetAlbedo(mImage->AsTexture())
                                 .Build();
            quad.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            quad.entityId  = 1;
            mScene.Add(quad);

            mLog = mCompute->CreateBuffer<std::uint32_t>(8);
            mLog->Upload(std::vector<std::uint32_t>(8, 0));

            if (!fra::Advanced(*mRenderer).SetViewportTarget(kSize, kSize))
                gResults->error = "Failed to set the viewport target";
        }

        fra::Scene                                  mScene;
        skr::Arc<fra::ComputeContext>               mCompute;
        skr::Arc<fra::ComputeImage>                 mImage;
        skr::Arc<fra::ComputeBuffer<std::uint32_t>> mLog;
        std::filesystem::path                       mReloadPath;
        skr::Arc<fra::ComputeShader>                mReload;
        skr::Arc<fra::ComputeBuffer<std::uint32_t>> mResult;
        unsigned                                    mFrames = 0;
    };

    Results RunComputeApp()
    {
        Results results;
        gResults = &results;
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    options.SetTitle("Freya compute")
                                        .SetWidth(128)
                                        .SetHeight(128)
                                        .SetVSync(false)
                                        .SetFullscreen(false)
                                        .SetClearColor(
                                            fra::Vec4(0.f, 0.f, 0.f, 1.f))
                                        .SetIblIntensity(0.0f)
                                        .SetAmbient(fra::Vec3(1.0f), 0.3f);
                                });
                        })
                    .Build<ComputeApp>();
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

TEST(ComputeTest, RunsShadersSharingResourcesInFrameOrder)
{
    const auto r = RunComputeApp();
    ASSERT_TRUE(r.error.empty()) << r.error;

    std::vector<std::uint32_t> expected(kCount);
    std::iota(expected.begin(), expected.end(), 10u);
    EXPECT_EQ(r.first, expected);
    for (auto& value : expected)
        value *= 3;
    EXPECT_EQ(r.scaled, expected);
    std::iota(expected.begin(), expected.end(), 1000u);
    EXPECT_EQ(r.second, expected);
    EXPECT_EQ(r.uploaded, (std::vector<std::uint32_t> { 11, 7, 8, 9, 15 }));

    // Two groups from the indirect arguments: count, then the values.
    EXPECT_EQ(r.indirect,
              (std::vector<std::uint32_t> { 2, 5, 5, 0, 0, 0, 0, 0 }));
    EXPECT_EQ(r.volume, std::vector<std::uint32_t> { 512 });
    ASSERT_EQ(r.sampled.size(), 1u);
    EXPECT_EQ(r.sampled[0].value.x, 0.0f);
    EXPECT_EQ(r.sampled[0].value.y, 1.0f);
    EXPECT_EQ(r.rejected, 7u);

    EXPECT_EQ(r.reloaded, std::vector<std::uint32_t> { 2 });
    // A source that does not compile keeps the previous pipeline.
    EXPECT_EQ(r.brokenEdit, std::vector<std::uint32_t> { 2 });

    const std::vector<std::uint32_t> order { 5, 0, 1, 2, 3, 4, 0, 0 };
    EXPECT_EQ(r.order, order);
    EXPECT_EQ(r.asyncValues, order);
    EXPECT_EQ(r.framesToAsync, 3u);

    // append.comp is shared by two shader objects, so it compiles once while
    // referenced.
    EXPECT_GE(r.pipelines, 7u);

    // The material samples the green image painted by compute.
    EXPECT_GT(r.materialGreen, r.materialRed + 30);
}
