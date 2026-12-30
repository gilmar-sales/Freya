#ifndef FREYA_SHADER_ROOT
    #define FREYA_SHADER_ROOT "./Resources/Shaders"
#endif

#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Advanced.hpp>
#include <Freya/Asset/SceneInstanceUpload.hpp>
#include <Freya/Freya.hpp>
#include <Freya/Math/Math.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// Renders a list of "shots" in one window. Each shot sets the renderer state
// (clouds, wind, geometry, camera), waits for it to settle, then captures the
// viewport. Shots run in order, so one window serves a whole comparison.
namespace
{
    constexpr std::uint32_t kSize         = 256;
    constexpr unsigned      kSettleFrames = 8;
    constexpr unsigned      kMaxFrames    = 4000;
    /// Fixed pass time (freya.time). The wind and cloud drift run on their own
    /// clock, which advances with frame time and cannot be set; shots that
    /// need a known wind phase pace their frames instead (Run::paced).
    constexpr float kPassTime = 3.7f;

    class ShotApp;
    using ShotFn = std::function<void(ShotApp&)>;

    /// GPU ms of the frame stages, averaged over one shot's settle frames.
    struct ShotTiming
    {
        float composite  = 0.0f; ///< Composite stage, which records the clouds
        float total      = 0.0f;
        unsigned samples = 0;
    };

    struct Run
    {
        std::function<void(fra::EngineOptionsBuilder&)> configure;
        std::function<void(ShotApp&)>                   startUp;
        std::vector<ShotFn>                             shots;
        std::vector<fra::ViewportCapture>               images;
        std::vector<ShotTiming>                         timings;
        std::string                                     error;
        std::uint32_t                                   size = kSize;
        /// Sleep 100 ms per frame. Freya clamps the wind clock step to 100 ms,
        /// so every frame then advances the clock by exactly 0.1 s.
        bool paced = false;
    };

    Run* gRun = nullptr;

    class ShotApp final : public fra::AbstractApplication
    {
      public:
        explicit ShotApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            try
            {
                const auto root = GetRootServiceProvider();
                mMeshPool       = root->GetService<fra::MeshPool>();
                mMaterialPool   = root->GetService<fra::MaterialPool>();
                mTexturePool    = root->GetService<fra::TexturePool>();
                mRenderer->SetPassTime(kPassTime);
                if (!fra::Advanced(*mRenderer)
                         .SetViewportTarget(gRun->size, gRun->size))
                    Fail("Failed to set the viewport target");
                if (gRun->startUp)
                    gRun->startUp(*this);
            }
            catch (const std::exception& ex)
            {
                Fail(std::string("StartUp: ") + ex.what());
            }
        }

        void Update() override
        {
            if (gRun->paced)
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            auto advanced = fra::Advanced(*mRenderer);
            if (mRequested)
            {
                fra::ViewportCapture image;
                if (advanced.TryConsumeViewportCapture(image))
                {
                    gRun->images.push_back(std::move(image));
                    ++mIndex;
                    mFrame     = 0;
                    mRequested = false;
                }
            }
            if (!gRun->error.empty() || mIndex >= gRun->shots.size() ||
                ++mTotal > kMaxFrames)
            {
                if (gRun->error.empty() && mIndex < gRun->shots.size())
                    Fail("timed out before every shot was captured");
                mWindow->Close();
                return;
            }

            if (mFrame == 0)
            {
                ResetView();
                gRun->timings.emplace_back();
                gRun->shots[mIndex](*this);
            }
            ++mFrame;
            // GPU timing reports a frame or two behind. Sample only after the
            // shot has been running for a few frames, so the stages belong to
            // it.
            if (mFrame > 4 && mFrame <= kSettleFrames)
                SampleTiming();
            if (!mRequested && mFrame > kSettleFrames)
            {
                mRequested = advanced.RequestViewportCapture();
                if (!mRequested)
                    Fail("viewport capture request refused");
            }

            mRenderer->UpdateCamera(mEye, mTarget, mUp, mFov, mNear, mFar);
            mRenderer->BeginFrame();
            mGeometry.Upload(*mRenderer);
            mRenderer->EndFrame([] {});
        }

        // --- Helpers for shot setup ------------------------------------

        fra::Renderer&                     Gfx() { return *mRenderer; }
        fra::MeshPool&                     Meshes() { return *mMeshPool; }
        fra::TexturePool&                  Textures() { return *mTexturePool; }
        const skr::Arc<fra::MaterialPool>& Materials() { return mMaterialPool; }
        fra::Scene&                        Geometry() { return mGeometry; }
        skr::Arc<fra::LightService>        Lights()
        {
            return GetMainServiceProvider()->GetService<fra::LightService>();
        }

        void View(const fra::Vec3& eye, const fra::Vec3& target,
                  const fra::Vec3& up = fra::Vec3(0.0f, 1.0f, 0.0f))
        {
            mEye    = eye;
            mTarget = target;
            mUp     = up;
        }

        /// Replaces the static batch (the previous one is destroyed).
        void SetBatch(std::span<const fra::SceneInstanceUpload> instances)
        {
            if (mBatch.IsValid())
                (void) mRenderer->DestroyStaticInstances(mBatch);
            mBatch = mRenderer->CreateStaticInstances(instances);
            if (!mBatch.IsValid())
                Fail("CreateStaticInstances failed");
        }

        void Fail(const std::string& message)
        {
            if (gRun->error.empty())
                gRun->error = message;
        }

      private:
        void SampleTiming()
        {
            fra::FrameGpuTimingSample sample {};
            if (!mRenderer->PollFrameGpuTiming(sample) || !sample.enabled)
                return;
            auto& timing = gRun->timings.back();
            for (std::uint32_t i = 0; i < sample.stageCount; ++i)
                if (std::strcmp(sample.stages[i].name, "Composite") == 0)
                    timing.composite += sample.stages[i].gpuMs;
            timing.total += sample.totalGpuMs;
            ++timing.samples;
        }

        void ResetView()
        {
            mEye = fra::Vec3(0.0f, 2.0f, 0.0f);
            // Towards the sun's azimuth, about 3.4 deg up. Looking at the sun
            // lets the clouds catch its forward scattering; looking away
            // leaves them back-lit and faint.
            mTarget = fra::Vec3(8.0f, 2.6f, 6.0f);
            mUp     = fra::Vec3(0.0f, 1.0f, 0.0f);
            mFov    = 1.0472f; // 60 deg
            mNear   = 0.1f;
            mFar    = 2000.0f;
            mGeometry.Clear();
        }

        skr::Arc<fra::MeshPool>     mMeshPool;
        skr::Arc<fra::MaterialPool> mMaterialPool;
        skr::Arc<fra::TexturePool>  mTexturePool;
        fra::Scene                  mGeometry;
        fra::StaticInstancesHandle  mBatch;
        fra::Vec3                   mEye {}, mTarget {}, mUp {};
        float                       mFov = 0.0f, mNear = 0.0f, mFar = 0.0f;
        std::size_t                 mIndex     = 0;
        unsigned                    mFrame     = 0;
        unsigned                    mTotal     = 0;
        bool                        mRequested = false;
    };

    void ApplyClouds(ShotApp& app, const bool enabled, const float coverage)
    {
        fra::CloudSettings c;
        c.enabled  = enabled;
        c.coverage = coverage;
        app.Gfx().SetClouds(c);
    }

    Run RunShots(std::function<void(fra::EngineOptionsBuilder&)> configure,
                 std::function<void(ShotApp&)>                   startUp,
                 std::vector<ShotFn> shots, const std::uint32_t size = kSize,
                 const bool paced = false)
    {
        Run run;
        run.configure = std::move(configure);
        run.startUp   = std::move(startUp);
        run.shots     = std::move(shots);
        run.size      = size;
        run.paced     = paced;
        gRun          = &run;
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [&run](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [&run](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    FreyaGpuTests::ApplyTestUpscaler(options);
                                    options.SetWidth(run.size)
                                        .SetHeight(run.size)
                                        .SetVSync(false)
                                        .SetFullscreen(false);
                                    run.configure(options);
                                });
                        })
                    .Build<ShotApp>();
            app->Run();
        }
        catch (const std::exception& ex)
        {
            run.error = std::string("Vulkan/Freya init: ") + ex.what();
        }
        gRun = nullptr;
        return run;
    }

    /// Per-channel difference statistics over a row range.
    struct Diff
    {
        int      max       = 0;
        double   mean      = 0.0;
        unsigned differing = 0; ///< pixels with a channel off by > 8
        unsigned pixels    = 0;
    };

    int PixelDelta(const fra::ViewportCapture& a, const fra::ViewportCapture& b,
                   std::uint32_t x, std::uint32_t y)
    {
        const std::size_t i = (std::size_t { y } * a.width + x) * 4;
        int               d = 0;
        for (std::size_t c = 0; c < 3; ++c)
            d = std::max(d, std::abs(int(a.rgba[i + c]) - int(b.rgba[i + c])));
        return d;
    }

    Diff Compare(const fra::ViewportCapture& a, const fra::ViewportCapture& b,
                 std::uint32_t firstRow, std::uint32_t endRow)
    {
        Diff   out;
        double sum = 0.0;
        for (std::uint32_t y = firstRow; y < endRow; ++y)
            for (std::uint32_t x = 0; x < a.width; ++x)
            {
                const int d = PixelDelta(a, b, x, y);
                out.max     = std::max(out.max, d);
                sum += d;
                out.differing += d > 8 ? 1u : 0u;
                ++out.pixels;
            }
        out.mean = out.pixels ? sum / out.pixels : 0.0;
        return out;
    }

    /// Pixels that are not the black clear colour.
    unsigned Covered(const fra::ViewportCapture& image)
    {
        unsigned count = 0;
        for (std::size_t i = 0; i < image.rgba.size(); i += 4)
            count += std::max({ image.rgba[i], image.rgba[i + 1],
                                image.rgba[i + 2] }) > 8
                         ? 1u
                         : 0u;
        return count;
    }

    /// Background pixels between the first and last covered pixel of each
    /// row. A convex silhouette has none; holes from a broken depth/G-buffer
    /// match show up here.
    unsigned RowGaps(const fra::ViewportCapture& image)
    {
        unsigned gaps = 0;
        for (std::uint32_t y = 0; y < image.height; ++y)
        {
            auto covered = [&](std::uint32_t x) {
                const auto* p =
                    &image.rgba[(std::size_t { y } * image.width + x) * 4];
                return std::max({ p[0], p[1], p[2] }) > 8;
            };
            std::uint32_t first = image.width, last = 0;
            for (std::uint32_t x = 0; x < image.width; ++x)
                if (covered(x))
                {
                    first = std::min(first, x);
                    last  = x;
                }
            for (std::uint32_t x = first; x < last && first < image.width; ++x)
                gaps += covered(x) ? 0u : 1u;
        }
        return gaps;
    }

    /// Share of the pixels in [x0, x1) x [y0, y1) that differ from @p ref by
    /// more than 8 in some colour channel.
    double ChangedShare(const fra::ViewportCapture& ref,
                        const fra::ViewportCapture& image, std::int64_t x0,
                        std::int64_t y0, std::int64_t x1, std::int64_t y1)
    {
        std::int64_t n = 0, hit = 0;
        for (std::int64_t y = std::max<std::int64_t>(0, y0);
             y < std::min<std::int64_t>(image.height, y1); ++y)
            for (std::int64_t x = std::max<std::int64_t>(0, x0);
                 x < std::min<std::int64_t>(image.width, x1); ++x)
            {
                ++n;
                hit += PixelDelta(ref, image, static_cast<std::uint32_t>(x),
                                  static_cast<std::uint32_t>(y)) > 8
                           ? 1
                           : 0;
            }
        return n ? double(hit) / double(n) : 0.0;
    }

    /// Share of the pixels that @p ref covers, among rows [y0, y1), which
    /// differ between @p a and @p b by more than 8.
    double ChangedShareOfCovered(
        const fra::ViewportCapture& ref, const fra::ViewportCapture& a,
        const fra::ViewportCapture& b, std::uint32_t y0, std::uint32_t y1)
    {
        std::uint64_t n = 0, hit = 0;
        for (std::uint32_t y = y0; y < y1; ++y)
            for (std::uint32_t x = 0; x < ref.width; ++x)
            {
                const auto* p =
                    &ref.rgba[(std::size_t { y } * ref.width + x) * 4];
                if (std::max({ p[0], p[1], p[2] }) <= 8)
                    continue;
                ++n;
                hit += PixelDelta(a, b, x, y) > 8 ? 1 : 0;
            }
        return n ? double(hit) / double(n) : 0.0;
    }

    /// Diff picture for a human: the reference dimmed, and every pixel that
    /// changed by more than 8 in red.
    fra::ViewportCapture DiffImage(const fra::ViewportCapture& a,
                                   const fra::ViewportCapture& b)
    {
        fra::ViewportCapture out;
        out.width  = a.width;
        out.height = a.height;
        out.rgba.assign(a.rgba.size(), 255);
        for (std::uint32_t y = 0; y < a.height; ++y)
            for (std::uint32_t x = 0; x < a.width; ++x)
            {
                const std::size_t i = (std::size_t { y } * a.width + x) * 4;
                if (PixelDelta(a, b, x, y) > 8)
                {
                    out.rgba[i]     = 255;
                    out.rgba[i + 1] = 0;
                    out.rgba[i + 2] = 0;
                }
                else
                    for (std::size_t c = 0; c < 3; ++c)
                        out.rgba[i + c] =
                            static_cast<std::uint8_t>(a.rgba[i + c] * 0.35f);
            }
        return out;
    }

    struct V3
    {
        double x, y, z;
    };
    V3 Sub(const V3& a, const V3& b)
    {
        return { a.x - b.x, a.y - b.y, a.z - b.z };
    }
    double Dot(const V3& a, const V3& b)
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }
    V3 Cross(const V3& a, const V3& b)
    {
        return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
                 a.x * b.y - a.y * b.x };
    }
    V3 Unit(const V3& a)
    {
        const double l = std::sqrt(Dot(a, a));
        return { a.x / l, a.y / l, a.z / l };
    }

    /// Pixel position of world point @p p for a square image rendered from
    /// @p eye towards @p target with vertical fov @p fov (radians).
    /// Returns false when the point is behind the camera.
    bool Project(const fra::Vec3& eye, const fra::Vec3& target,
                 const fra::Vec3& up, const float fov, const std::uint32_t size,
                 const fra::Vec3& p, double& px, double& py)
    {
        const V3     e { eye.x, eye.y, eye.z };
        const V3     f     = Unit(Sub({ target.x, target.y, target.z }, e));
        const V3     r     = Unit(Cross(f, { up.x, up.y, up.z }));
        const V3     u     = Cross(r, f);
        const V3     v     = Sub({ p.x, p.y, p.z }, e);
        const double depth = Dot(v, f);
        if (depth <= 0.0)
            return false;
        const double t  = std::tan(fov * 0.5);
        const double nx = Dot(v, r) / depth / t;
        const double ny = Dot(v, u) / depth / t;
        px              = (nx * 0.5 + 0.5) * size;
        py              = (1.0 - (ny * 0.5 + 0.5)) * size;
        return true;
    }

    // --- Minimal PNG writer (stored deflate blocks, no dependencies) -----

    std::uint32_t Crc32(const std::vector<std::uint8_t>& bytes,
                        const std::size_t                first)
    {
        std::uint32_t crc = 0xFFFFFFFFu;
        for (std::size_t i = first; i < bytes.size(); ++i)
        {
            crc ^= bytes[i];
            for (int k = 0; k < 8; ++k)
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    void Put32(std::vector<std::uint8_t>& out, const std::uint32_t v)
    {
        out.push_back(std::uint8_t(v >> 24));
        out.push_back(std::uint8_t(v >> 16));
        out.push_back(std::uint8_t(v >> 8));
        out.push_back(std::uint8_t(v));
    }

    void PngChunk(std::vector<std::uint8_t>&       png, const char (&type)[5],
                  const std::vector<std::uint8_t>& data)
    {
        Put32(png, static_cast<std::uint32_t>(data.size()));
        const auto start = png.size();
        png.insert(png.end(), type, type + 4);
        png.insert(png.end(), data.begin(), data.end());
        Put32(png, Crc32(png, start));
    }

    bool WritePng(const std::filesystem::path& path,
                  const fra::ViewportCapture&  image)
    {
        // Raw scanlines, each prefixed with filter type 0.
        std::vector<std::uint8_t> raw;
        raw.reserve((std::size_t { image.width } * 4 + 1) * image.height);
        for (std::uint32_t y = 0; y < image.height; ++y)
        {
            raw.push_back(0);
            const auto* row = &image.rgba[std::size_t { y } * image.width * 4];
            raw.insert(raw.end(), row, row + std::size_t { image.width } * 4);
        }

        // zlib: header, stored blocks of at most 65535 bytes, Adler-32.
        std::vector<std::uint8_t> z = { 0x78, 0x01 };
        for (std::size_t pos = 0; pos < raw.size() || pos == 0;)
        {
            const auto len = static_cast<std::uint16_t>(
                std::min<std::size_t>(65535, raw.size() - pos));
            const bool last = pos + len >= raw.size();
            z.push_back(last ? 1u : 0u);
            z.push_back(std::uint8_t(len));
            z.push_back(std::uint8_t(len >> 8));
            z.push_back(std::uint8_t(~len));
            z.push_back(std::uint8_t((~len) >> 8));
            z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + len);
            pos += len;
            if (last)
                break;
        }
        std::uint32_t a = 1, b = 0;
        for (const auto byte : raw)
        {
            a = (a + byte) % 65521u;
            b = (b + a) % 65521u;
        }
        Put32(z, (b << 16) | a);

        std::vector<std::uint8_t> png = { 0x89, 'P',  'N',  'G',
                                          '\r', '\n', 0x1A, '\n' };
        std::vector<std::uint8_t> ihdr;
        Put32(ihdr, image.width);
        Put32(ihdr, image.height);
        ihdr.insert(ihdr.end(), { 8, 6, 0, 0, 0 }); // 8-bit RGBA
        PngChunk(png, "IHDR", ihdr);
        PngChunk(png, "IDAT", z);
        PngChunk(png, "IEND", {});

        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(png.data()),
                   static_cast<std::streamsize>(png.size()));
        return file.good();
    }

    /// Writes the image when FREYA_TEST_ARTIFACTS names a directory.
    void MaybeSavePng(const std::string&          name,
                      const fra::ViewportCapture& image)
    {
        const char* dir = std::getenv("FREYA_TEST_ARTIFACTS");
        if (!dir || !*dir)
            return;
        const auto path = std::filesystem::path(dir) / name;
        if (!WritePng(path, image))
            ADD_FAILURE() << "could not write " << path.string();
    }

    // --- Scene content -------------------------------------------------------

    /// A wide, flat quad facing +Z, from y0 to y1 at depth z.
    fra::MeshHandle CreateWall(fra::MeshPool& pool, const float y0,
                               const float y1, const float z)
    {
        const fra::Vec3 corners[4] = {
            { -20.f, y0, z },
            { 20.f, y0, z },
            { 20.f, y1, z },
            { -20.f, y1, z },
        };
        std::vector<fra::Vertex> verts(4);
        for (int i = 0; i < 4; ++i)
        {
            verts[i].position = corners[i];
            verts[i].color    = fra::Vec3(1.0f);
            verts[i].normal   = fra::Vec3(0.0f, 0.0f, 1.0f);
            verts[i].tangent  = fra::Vec3(1.0f, 0.0f, 0.0f);
        }
        return pool.CreateMesh(verts, { 0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2 });
    }

    /// An axis-aligned box standing on y = 0, 1 m tall, 0.3 m square.
    fra::MeshHandle CreatePlant(fra::MeshPool& pool)
    {
        constexpr float hw = 0.15f, h = 1.0f;
        const fra::Vec3 corners[8] = {
            { -hw, 0.f, -hw }, { hw, 0.f, -hw }, { -hw, h, -hw },
            { hw, h, -hw },    { -hw, 0.f, hw }, { hw, 0.f, hw },
            { -hw, h, hw },    { hw, h, hw },
        };
        std::vector<fra::Vertex> verts(8);
        for (int i = 0; i < 8; ++i)
        {
            verts[i].position = corners[i];
            verts[i].color    = fra::Vec3(1.0f);
            verts[i].normal   = fra::Vec3(0.0f, 1.0f, 0.0f);
            verts[i].tangent  = fra::Vec3(1.0f, 0.0f, 0.0f);
            verts[i].texCoord = fra::Vec2(0.0f);
        }
        return pool.CreateMesh(
            verts, {
                       0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7, 0, 2, 4, 2, 6, 4,
                       1, 5, 3, 3, 5, 7, 2, 3, 6, 3, 7, 6, 0, 4, 1, 1, 4, 5,
                   });
    }

    fra::SceneInstanceUpload Instance(const fra::MeshHandle         mesh,
                                      const fra::MaterialHandle     material,
                                      const fra::SceneInstanceFlags flags)
    {
        fra::SceneInstanceUpload u {};
        u.transform.position = fra::Vec3(0.0f);
        u.mesh               = mesh;
        u.material           = material;
        u.entityId           = 1;
        u.flags              = flags;
        return u;
    }

    fra::Scene::Instance Quad(const fra::MeshHandle     mesh,
                              const fra::MaterialHandle material)
    {
        fra::Scene::Instance quad {};
        quad.mesh      = mesh;
        quad.material  = material;
        quad.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
        quad.entityId  = 1;
        return quad;
    }
} // namespace

// ---------------------------------------------------------------------------
// Volumetric clouds
// ---------------------------------------------------------------------------

// In a Physical window the directional light is the sun of the clouds and of
// the sky's fog: without one neither is lit by it.
TEST(Atmosphere, PhysicalSunLightsCloudsAndSkyFog)
{
    const auto clouds = [](const bool enabled) -> ShotFn {
        return [enabled](ShotApp& app) { ApplyClouds(app, enabled, 0.9f); };
    };
    const auto fog = [](ShotApp& app) {
        ApplyClouds(app, false, 0.0f);
        app.Gfx().SetFog(true);
        fra::FogSettings settings;
        settings.density      = 0.02f;
        settings.color        = fra::Vec3(0.0f);
        settings.sunInScatter = 1.0f;
        app.Lights()->SetFogSettings(settings);
    };
    const auto withSun = [](ShotFn shot) -> ShotFn {
        return [shot](ShotApp& app) {
            app.Gfx().SetFog(false);
            if (app.Lights()->GetLightCount() == 0)
                app.Lights()->AddLight(fra::MakeDirectionalLight(
                    fra::Vec3(-0.8f, -0.3f, -0.6f), fra::Vec3(1.0f), 50000.0f));
            shot(app);
        };
    };

    const auto run = RunShots(
        [](fra::EngineOptionsBuilder& options) {
            options.SetTitle("Freya atmosphere physical sun")
                .SetLightUnits(fra::LightUnits::Physical)
                .SetEv100(13.0f)
                .SetAmbient(fra::Vec3(1.0f), 0.0f)
                .SetSkyMode(fra::SkyMode::Procedural)
                .SetSkyColors(fra::Vec3(500.0f), fra::Vec3(500.0f),
                              fra::Vec3(500.0f));
        },
        [](ShotApp&) {},
        { clouds(true), fog, withSun(clouds(true)), withSun(fog) });

    ASSERT_TRUE(run.error.empty()) << run.error;
    ASSERT_EQ(run.images.size(), 4u);
    const auto mean = [&](const std::size_t i) {
        const auto& image = run.images[i];
        double      sum   = 0.0;
        for (std::size_t p = 0; p < image.rgba.size(); p += 4)
            sum += image.rgba[p];
        return sum / (image.rgba.size() / 4);
    };
    EXPECT_GT(mean(2), mean(0) + 10.0) << "clouds";
    EXPECT_GT(mean(3), mean(1) + 10.0) << "fog";
}

TEST(Atmosphere, CloudsOnlyChangeTheSky)
{
    fra::MeshHandle     wallMesh;
    fra::MaterialHandle wallMaterial;

    // Clouds are set per shot. The sun is fixed so that the shot is lit the
    // same way as the sky-only frames.
    auto clouds = [](const bool enabled, const float coverage) -> ShotFn {
        return [enabled, coverage](ShotApp& app) {
            ApplyClouds(app, enabled, coverage);
        };
    };
    auto withWall = [&](const bool enabled, const float coverage) -> ShotFn {
        return [&wallMesh, &wallMaterial, enabled, coverage](ShotApp& app) {
            app.View(fra::Vec3(0.0f, 2.0f, 0.0f),
                     fra::Vec3(0.0f, 2.6f, -10.0f)); // wall is at z = -8
            app.Geometry().Add(Quad(wallMesh, wallMaterial));
            ApplyClouds(app, enabled, coverage);
        };
    };
    auto belowHorizon = [](const bool enabled, const float coverage) -> ShotFn {
        return [enabled, coverage](ShotApp& app) {
            app.View(fra::Vec3(0.0f, 2.0f, 0.0f),
                     fra::Vec3(0.0f, -10.0f, -10.0f)); // ~45 deg down
            ApplyClouds(app, enabled, coverage);
        };
    };

    const auto run = RunShots(
        [](fra::EngineOptionsBuilder& options) {
            options.SetTitle("Freya atmosphere clouds")
                .SetIblIntensity(0.0f)
                .SetAmbient(fra::Vec3(1.0f), 0.6f)
                .SetSkyMode(fra::SkyMode::Procedural)
                .SetSkySun(fra::Vec3(0.4f, 0.5f, 0.3f), 1.0f);
        },
        [&](ShotApp& app) {
            wallMesh     = CreateWall(app.Meshes(), -10.0f, 2.0f, -8.0f);
            wallMaterial = fra::MaterialBuilder(app.Materials())
                               .SetAlbedoFactor({ 0.6f, 0.6f, 0.6f, 1.0f })
                               .Build();
        },
        {
            clouds(false, 0.9f),       // 0 A: sky only
            clouds(true, 0.9f),        // 1 B: overcast
            clouds(false, 0.9f),       // 2 A again
            clouds(true, 0.0f),        // 3 C: coverage 0
            withWall(false, 0.9f),     // 4 wall, no clouds
            withWall(true, 0.9f),      // 5 wall, clouds
            belowHorizon(false, 0.9f), // 6 looking down, no clouds
            belowHorizon(true, 0.9f),  // 7 looking down, clouds
        });

    ASSERT_TRUE(run.error.empty()) << run.error;
    ASSERT_EQ(run.images.size(), 8u);
    const auto& A  = run.images[0];
    const auto& B  = run.images[1];
    const auto& A2 = run.images[2];
    const auto& C  = run.images[3];
    const auto& Wo = run.images[4];
    const auto& Wc = run.images[5];
    const auto& Do = run.images[6];
    const auto& Dc = run.images[7];
    ASSERT_EQ(B.width, kSize);
    ASSERT_EQ(B.height, kSize);

    // Sky-only rows: the top 40%. Geometry rows: the bottom 40%. The wall's
    // top edge is on the horizon, so the band between them is not checked.
    const std::uint32_t skyEnd   = kSize * 4 / 10;
    const std::uint32_t geoBegin = kSize * 6 / 10;

    MaybeSavePng("atmosphere_clouds.png", B);

    // Clouds disabled twice: the frame must come back unchanged.
    const auto repeat = Compare(A, A2, 0, kSize);
    EXPECT_LE(repeat.max, 2) << "disabled clouds are not repeatable";

    // Clouds on at coverage 0.9 must change the sky clearly.
    const auto onSky = Compare(A, B, 0, skyEnd);
    std::cout << "[clouds] sky A/B: max " << onSky.max << ", mean "
              << onSky.mean << ", differing " << onSky.differing << "/"
              << onSky.pixels << "\n";
    EXPECT_GT(onSky.differing, onSky.pixels / 20)
        << "overcast clouds barely changed the sky";

    // Coverage 0 must be (nearly) the same as no clouds.
    const auto zero = Compare(A, C, 0, kSize);
    std::cout << "[clouds] coverage 0 vs off: max " << zero.max << ", mean "
              << zero.mean << "\n";
    EXPECT_LE(zero.mean, 1.0) << "coverage 0 is not clear sky";
    EXPECT_LE(zero.max, 8);

    // Geometry in front of the clouds: its pixels are untouched.
    const auto wall = Compare(Wo, Wc, geoBegin, kSize);
    std::cout << "[clouds] wall vs wall+clouds: max " << wall.max << "\n";
    EXPECT_LE(wall.max, 2) << "clouds changed geometry pixels";

    // The sky above the wall still gets the clouds.
    const auto wallSky = Compare(Wo, Wc, 0, skyEnd);
    EXPECT_GT(wallSky.differing, wallSky.pixels / 20)
        << "clouds missing above the wall";

    // Rays below the horizon never meet the cloud slab.
    const auto below = Compare(Do, Dc, 0, kSize);
    std::cout << "[clouds] below horizon: max " << below.max << "\n";
    EXPECT_LE(below.max, 2) << "clouds changed rays below the horizon";
}

// ---------------------------------------------------------------------------
// Foliage wind
// ---------------------------------------------------------------------------

TEST(Atmosphere, WindMovesOnlyPackedInstancesAboveTheBase)
{
    fra::MeshHandle     plantMesh;
    fra::MaterialHandle plantMaterial;

    // A 1 m plant standing on y = 0, wind blowing along +X.
    auto shot = [&](const bool packed, const float strength) {
        return [&plantMesh, &plantMaterial, packed, strength](ShotApp& app) {
            fra::WindSettings wind;
            wind.direction = fra::Vec2(1.0f, 0.0f);
            wind.strength  = strength;
            app.Gfx().SetWind(wind);
            app.View(fra::Vec3(0.0f, 0.5f, 2.5f), fra::Vec3(0.0f, 0.5f, 0.0f));
            const auto flags =
                packed ? fra::PackWind(fra::SceneInstanceFlags::CastShadows,
                                       1.0f, 0.0f)
                       : fra::SceneInstanceFlags::CastShadows;
            const std::vector<fra::SceneInstanceUpload> batch = {
                Instance(plantMesh, plantMaterial, flags),
            };
            app.SetBatch(batch);
        };
    };

    const auto run = RunShots(
        [](fra::EngineOptionsBuilder& options) {
            // Geometry only: ambient occlusion at the base would follow the
            // swaying top, and a bloom halo would count as silhouette.
            options.SetTitle("Freya foliage wind")
                .SetSsaoQuality(fra::SsaoQuality::Off)
                .SetEnableBloom(false)
                .SetClearColor(fra::Vec4(0.0f, 0.0f, 0.0f, 1.0f))
                .SetIblIntensity(0.0f)
                .SetAmbient(fra::Vec3(1.0f), 1.0f);
        },
        [&](ShotApp& app) {
            plantMesh     = CreatePlant(app.Meshes());
            plantMaterial = fra::MaterialBuilder(app.Materials())
                                .SetAlbedoFactor({ 0.8f, 0.8f, 0.8f, 1.0f })
                                .SetFlags(fra::MaterialFlags::DoubleSided)
                                .Build();
        },
        {
            shot(false, 0.0f), // 0 no flags, no wind: the baseline
            shot(true, 0.0f),  // 1 packed, strength 0
            shot(false, 0.3f), // 2 no flags, wind on
            shot(true, 0.3f),  // 3 packed, wind on
        });

    ASSERT_TRUE(run.error.empty()) << run.error;
    ASSERT_EQ(run.images.size(), 4u);
    const auto& base   = run.images[0];
    const auto& zero   = run.images[1];
    const auto& unpack = run.images[2];
    const auto& moved  = run.images[3];

    // Strength 0 and unpacked instances return before any arithmetic.
    EXPECT_EQ(zero.rgba, base.rgba) << "packed instance changed at strength 0";
    EXPECT_EQ(unpack.rgba, base.rgba)
        << "unpacked instance was moved by the wind";

    // The plant must move.
    const auto all = Compare(base, moved, 0, kSize);
    std::cout << "[wind] moved vs base: max " << all.max << ", differing "
              << all.differing << "\n";
    EXPECT_GT(all.differing, 200u) << "wind did not move the plant";

    // The bottom of the plant (a few rows above its base) stays put.
    std::uint32_t lastRow = 0;
    for (std::uint32_t y = 0; y < kSize; ++y)
        for (std::uint32_t x = 0; x < kSize; ++x)
        {
            const auto* p = &base.rgba[(std::size_t { y } * kSize + x) * 4];
            if (std::max({ p[0], p[1], p[2] }) > 8)
                lastRow = y;
        }
    ASSERT_GT(lastRow, 0u) << "the plant is not on screen";
    // The box has no vertices between base and top, so its edges shear
    // linearly, about a fifth of a pixel per row: only the two bottom rows
    // stay put, give or take an edge pixel each side.
    const auto bottom = Compare(base, moved, lastRow - 1, lastRow + 1);
    std::cout << "[wind] base band (2 rows): differing " << bottom.differing
              << "\n";
    EXPECT_LE(bottom.differing, 2u) << "the plant base moved";

    // No holes: a box is convex, so its silhouette has no background gaps,
    // and the covered area must stay comparable to the still plant.
    const unsigned coveredBase  = Covered(base);
    const unsigned coveredMoved = Covered(moved);
    const unsigned gapsBase     = RowGaps(base);
    const unsigned gapsMoved    = RowGaps(moved);
    std::cout << "[wind] covered base " << coveredBase << " moved "
              << coveredMoved << ", row gaps base " << gapsBase << " moved "
              << gapsMoved << "\n";
    EXPECT_GT(coveredBase, 1000u);
    EXPECT_GE(coveredMoved * 10, coveredBase * 9);
    EXPECT_LE(coveredMoved * 10, coveredBase * 11);
    EXPECT_LE(gapsMoved, gapsBase + 16u) << "holes in the moved plant";
}

// ---------------------------------------------------------------------------
// MyGame oak: foliage analysis on a real import
// ---------------------------------------------------------------------------

namespace
{
    /// Background pixels with covered pixels 2 px away on all four sides in
    /// rows [y0, y1). Inside a foliage mass, a card that fails to draw shows up
    /// as such a hole.
    unsigned EnclosedHoles(const fra::ViewportCapture& image, std::uint32_t y0,
                           std::uint32_t y1)
    {
        auto covered = [&](std::int64_t x, std::int64_t y) {
            if (x < 0 || y < 0 || x >= image.width || y >= image.height)
                return false;
            const auto* p =
                &image.rgba[(std::size_t { std::uint32_t(y) } * image.width +
                             std::uint32_t(x)) *
                            4];
            return std::max({ p[0], p[1], p[2] }) > 8;
        };
        unsigned holes = 0;
        for (std::uint32_t y = y0; y < y1; ++y)
            for (std::uint32_t x = 0; x < image.width; ++x)
            {
                if (covered(x, y))
                    continue;
                const std::int64_t xi = x, yi = y;
                if (covered(xi - 2, yi) && covered(xi + 2, yi) &&
                    covered(xi, yi - 2) && covered(xi, yi + 2))
                    ++holes;
            }
        return holes;
    }
} // namespace

TEST(Atmosphere, FoliageWindOnMyGameOakLeaves)
{
    const std::filesystem::path model =
        "/home/gilmar/dev/MyGame/Resources/Models/Vegetacao/CarvalhoFolhas.glb";
    const std::filesystem::path texture =
        "/home/gilmar/dev/MyGame/Resources/Textures/Vegetacao/"
        "CarvalhoFolhas.png";
    if (!std::filesystem::exists(model) || !std::filesystem::exists(texture))
        GTEST_SKIP() << "MyGame oak assets not found";

    constexpr std::uint32_t size = 512;

    std::vector<fra::MeshHandle> meshes;
    fra::MaterialHandle          material;

    // Strength and the static batch. The clock steps 0.1 s per frame (see
    // Run::paced), so the two shots of one strength are about 0.9 s apart.
    auto shot = [&](const float strength) -> ShotFn {
        return [&meshes, &material, strength](ShotApp& app) {
            fra::WindSettings wind;
            wind.direction = fra::Vec2(1.0f, 0.0f);
            wind.strength  = strength;
            app.Gfx().SetWind(wind);
            // 10 m out, looking at the middle of the 6 m tree.
            app.View(fra::Vec3(0.0f, 3.0f, 10.0f), fra::Vec3(0.0f, 3.0f, 0.0f));
            const auto flags =
                fra::PackWind(fra::SceneInstanceFlags::CastShadows, 1.0f, 0.0f);
            std::vector<fra::SceneInstanceUpload> batch;
            for (const auto mesh : meshes)
                batch.push_back(Instance(mesh, material, flags));
            app.SetBatch(batch);
        };
    };

    const auto run = RunShots(
        [](fra::EngineOptionsBuilder& options) {
            options.SetTitle("Freya MyGame oak wind")
                .SetClearColor(fra::Vec4(0.0f, 0.0f, 0.0f, 1.0f))
                .SetIblIntensity(0.0f)
                .SetAmbient(fra::Vec3(1.0f), 1.0f);
        },
        [&](ShotApp& app) {
            // Static import, which runs the foliage analysis. The glb's own
            // texture path points at a folder that is not in MyGame, and its
            // alpha cutoff is 0.5, so the material is built here with the
            // MyGame texture and the 0.07 cutoff.
            const auto submeshes =
                app.Meshes().CreateModelFromFile(model.string());
            if (submeshes.empty())
            {
                app.Fail("CreateModelFromFile returned no submeshes");
                return;
            }
            for (const auto& submesh : submeshes)
                meshes.push_back(submesh.mesh);
            const auto albedo =
                app.Textures().CreateTextureFromFile(texture.string());
            if (!albedo)
            {
                app.Fail("CreateTextureFromFile failed for the oak texture");
                return;
            }
            material =
                fra::MaterialBuilder(app.Materials())
                    .SetAlbedo(albedo)
                    .SetAlphaMode(fra::AlphaMode::Mask)
                    .SetAlphaCutoff(0.07f)
                    .SetFlags(fra::MaterialFlags::DoubleSided)
                    .SetDebugName("CarvalhoFolhas")
                    .Build();
        },
        {
            shot(0.0f),  // 0 still, clock A
            shot(0.0f),  // 1 still, clock B
            shot(0.08f), // 2 strength 0.08, clock A
            shot(0.08f), // 3 strength 0.08, clock B
            shot(0.3f),  // 4 strength 0.3, clock A
            shot(0.3f),  // 5 strength 0.3, clock B
        },
        size, true);

    ASSERT_TRUE(run.error.empty()) << run.error;
    ASSERT_EQ(run.images.size(), 6u);
    const auto& still0 = run.images[0];
    const auto& still1 = run.images[1];
    const auto& w08a   = run.images[2];
    const auto& w08b   = run.images[3];
    const auto& w30a   = run.images[4];
    const auto& w30b   = run.images[5];
    ASSERT_EQ(still0.width, size);

    MaybeSavePng("oak_still.png", still0);
    MaybeSavePng("oak_wind008_clockA.png", w08a);
    MaybeSavePng("oak_wind008_clockB.png", w08b);
    MaybeSavePng("oak_wind030_clockA.png", w30a);
    MaybeSavePng("oak_wind030_clockB.png", w30b);
    MaybeSavePng("oak_diff_wind008_A_vs_B.png", DiffImage(w08a, w08b));
    MaybeSavePng("oak_diff_wind030_A_vs_B.png", DiffImage(w30a, w30b));
    MaybeSavePng("oak_diff_still_vs_wind030.png", DiffImage(still0, w30a));

    // Silhouette rows of the still tree. Its base is the lowest covered row.
    std::uint32_t top = size, base = 0;
    unsigned      coveredStill = 0;
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x)
        {
            const auto* p = &still0.rgba[(std::size_t { y } * size + x) * 4];
            if (std::max({ p[0], p[1], p[2] }) > 8)
            {
                top  = std::min(top, y);
                base = std::max(base, y);
                ++coveredStill;
            }
        }
    ASSERT_GT(base, top + 60u) << "the oak is not on screen";
    // Leaves: the upper two thirds of the silhouette. Trunk base: the lowest
    // six rows, about 17 cm of the tree.
    const std::uint32_t leafEnd    = top + (base - top) * 2 / 3;
    const std::uint32_t trunkBegin = base - 6;
    std::cout << "[oak] silhouette rows " << top << ".." << base
              << ", leaf rows < " << leafEnd << ", trunk rows >= " << trunkBegin
              << ", covered " << coveredStill << "\n";

    // Strength 0 is clock-independent: packed, weight 1, but zero sway.
    const auto still = Compare(still0, still1, 0, size);
    std::cout << "[oak] still clock A vs B: max " << still.max << "\n";
    EXPECT_LE(still.max, 2) << "a still tree changes with the clock";

    struct Pair
    {
        const char*                 name;
        const fra::ViewportCapture* a;
        const fra::ViewportCapture* b;
        double                      minLeafShare;
    };
    // A still tree changes 0% of its leaf pixels between clocks. Moving cards
    // change far more; 25% is a floor well above that.
    const Pair pairs[] = {
        { "0.08", &w08a, &w08b, 0.25 },
        { "0.30", &w30a, &w30b, 0.25 },
    };
    for (const auto& pair : pairs)
    {
        const double leafShare =
            ChangedShareOfCovered(still0, *pair.a, *pair.b, top, leafEnd);
        const auto trunk = Compare(*pair.a, *pair.b, trunkBegin, base + 1);
        std::cout << "[oak] strength " << pair.name
                  << " clock A vs B: leaf pixels changed " << leafShare * 100.0
                  << " %, trunk base differing " << trunk.differing << "\n";
        EXPECT_GT(leafShare, pair.minLeafShare)
            << "leaves did not move at strength " << pair.name;
        EXPECT_LE(trunk.differing, 2u)
            << "trunk base moved at strength " << pair.name;
    }

    // Against the still tree at the same clock: the same two checks.
    const auto   trunk30 = Compare(still0, w30a, trunkBegin, base + 1);
    const double leaf30 =
        ChangedShareOfCovered(still0, still0, w30a, top, leafEnd);
    const auto   trunk08 = Compare(still0, w08a, trunkBegin, base + 1);
    const double leaf08 =
        ChangedShareOfCovered(still0, still0, w08a, top, leafEnd);
    std::cout << "[oak] still vs 0.08: leaves " << leaf08 * 100.0
              << " %, trunk base differing " << trunk08.differing << "\n";
    std::cout << "[oak] still vs 0.30: leaves " << leaf30 * 100.0
              << " %, trunk base differing " << trunk30.differing << "\n";
    EXPECT_LE(trunk30.differing, 2u) << "trunk base moved at 0.30";
    EXPECT_LE(trunk08.differing, 2u) << "trunk base moved at 0.08";

    // Coverage: cards move but the silhouette keeps its size.
    const unsigned covered30 = Covered(w30a);
    std::cout << "[oak] covered still " << coveredStill << ", 0.30 "
              << covered30 << "\n";
    EXPECT_GE(covered30 * 10u, coveredStill * 9u);
    EXPECT_LE(covered30 * 10u, coveredStill * 11u);

    // Holes: wind must not open holes in the canopy (count against the still
    // tree, which already has its natural gaps).
    const unsigned holesStill = EnclosedHoles(still0, top, base + 1);
    const unsigned holes30    = EnclosedHoles(w30a, top, base + 1);
    std::cout << "[oak] enclosed holes still " << holesStill << ", 0.30 "
              << holes30 << "\n";
    EXPECT_LE(holes30, holesStill + holesStill / 5u + 10u)
        << "wind opened holes in the canopy";
}

// ---------------------------------------------------------------------------
// Sky: cloud distribution and coverage, and regions
// ---------------------------------------------------------------------------

namespace
{
    /// 30 deg above the horizon, towards the sun's azimuth (the sun is at
    /// 45 deg elevation in ConfigureSky, so it stays above the horizon).
    const fra::Vec3 kSkyEye(0.0f, 2.0f, 0.0f);
    const fra::Vec3 kSkyTarget(69.3f, 52.0f, 52.0f);

    /// World XZ of a region on the left and one on the right of that view,
    /// both at the cloud layer height used for projection.
    const fra::Vec2 kClearZoneCenter(1960.0f, 720.0f);
    const fra::Vec2 kCloudyZoneCenter(1240.0f, 1680.0f);
    constexpr float kProjectHeight = 1900.0f;

    void ConfigureSky(fra::EngineOptionsBuilder& options)
    {
        options.SetTitle("Freya sky clouds")
            .SetIblIntensity(0.0f)
            .SetAmbient(fra::Vec3(1.0f), 0.6f)
            .SetSkyMode(fra::SkyMode::Procedural)
            .SetSkySun(fra::Vec3(0.4f, 0.5f, 0.3f), 1.0f);
    }

    struct SkyCase
    {
        bool                          clouds;
        float                         coverage;
        std::vector<fra::CloudRegion> regions   = {};
        bool                          fromAbove = false;
        fra::Vec3                     target    = kSkyTarget;
    };

    /// Unit direction at @p elevationDeg above the horizon and @p azimuthDeg
    /// (0 = +X, 90 = +Z), scaled to 100 m, for a target from kSkyEye.
    fra::Vec3 LookTarget(const float elevationDeg, const float azimuthDeg)
    {
        const float e = elevationDeg * 3.14159265f / 180.0f;
        const float a = azimuthDeg * 3.14159265f / 180.0f;
        return kSkyEye + fra::Vec3(100.0f * std::cos(e) * std::cos(a),
                                   100.0f * std::sin(e),
                                   100.0f * std::cos(e) * std::sin(a));
    }

    ShotFn SkyShot(SkyCase c)
    {
        return [c](ShotApp& app) {
            if (c.fromAbove)
                // 9 km up, 3 km above the layer top: the footprint is about 7.6
                // km.
                app.View(fra::Vec3(0.0f, 9000.0f, 0.0f),
                         fra::Vec3(0.0f, 0.0f, 0.0f),
                         fra::Vec3(0.0f, 0.0f, -1.0f));
            else
                app.View(kSkyEye, c.target);
            ApplyClouds(app, c.clouds, c.coverage);
            app.Gfx().SetCloudRegions(c.regions);
        };
    }

    fra::CloudRegion Zone(const fra::Vec2 center, const float coverage)
    {
        fra::CloudRegion r;
        r.center   = center;
        r.radius   = 600.0f;
        r.falloff  = 300.0f;
        r.coverage = coverage;
        return r;
    }

    /// Square window of @p half pixels around (cx, cy), clamped by the image.
    struct Window
    {
        std::int64_t x0, y0, x1, y1;
    };
    Window WindowAt(const double cx, const double cy, const std::int64_t half)
    {
        return { std::int64_t(cx) - half, std::int64_t(cy) - half,
                 std::int64_t(cx) + half, std::int64_t(cy) + half };
    }
} // namespace

TEST(Atmosphere, CloudCoverageSweepFromBelowAndAbove)
{
    constexpr std::uint32_t size = 512;
    const auto              run  = RunShots(
        ConfigureSky, nullptr,
        {
            SkyShot({ false, 0.0f }),           // 0 clouds off: reference
            SkyShot({ true, 0.2f }),            // 1
            SkyShot({ true, 0.5f }),            // 2
            SkyShot({ true, 0.9f }),            // 3
            SkyShot({ false, 0.0f, {}, true }), // 4 from above: reference
            SkyShot({ true, 0.5f, {}, true }),  // 5 from above
            // Review captures, not asserted: away from the sun (the sun is at
            // 37 deg azimuth), and low towards the horizon for repetition.
            SkyShot({ true, 0.9f, {}, false, LookTarget(30.0f, 216.9f) }),
            SkyShot({ true, 0.5f, {}, false, LookTarget(10.0f, 36.9f) }),
        },
        size, false);

    ASSERT_TRUE(run.error.empty()) << run.error;
    ASSERT_EQ(run.images.size(), 8u);
    ASSERT_EQ(run.timings.size(), 8u);
    MaybeSavePng("sky_away_from_sun_cov09.png", run.images[6]);
    MaybeSavePng("sky_low10_cov05.png", run.images[7]);
    const auto& off    = run.images[0];
    const auto& c02    = run.images[1];
    const auto& c05    = run.images[2];
    const auto& c09    = run.images[3];
    const auto& offTop = run.images[4];
    const auto& c05Top = run.images[5];

    MaybeSavePng("sky_below_off.png", off);
    MaybeSavePng("sky_below_cov02.png", c02);
    MaybeSavePng("sky_below_cov05.png", c05);
    MaybeSavePng("sky_below_cov09.png", c09);
    MaybeSavePng("sky_above_off.png", offTop);
    MaybeSavePng("sky_above_cov05.png", c05Top);
    MaybeSavePng("sky_diff_below_cov05.png", DiffImage(off, c05));
    MaybeSavePng("sky_diff_above_cov05.png", DiffImage(offTop, c05Top));

    // Share of the picture that differs from the clouds-off frame. It is a
    // proxy for covered sky: the view weights distance, so it is not the
    // world-area coverage the request names.
    const double s02  = ChangedShare(off, c02, 0, 0, size, size);
    const double s05  = ChangedShare(off, c05, 0, 0, size, size);
    const double s09  = ChangedShare(off, c09, 0, 0, size, size);
    const double sTop = ChangedShare(offTop, c05Top, 0, 0, size, size);
    std::cout << "[clouds] changed share vs off: 0.2 " << s02 << ", 0.5 " << s05
              << ", 0.9 " << s09 << ", from above 0.5 " << sTop << "\n";
    EXPECT_LT(s02, s05) << "coverage 0.5 is not more cloud than 0.2";
    EXPECT_LT(s05, s09) << "coverage 0.9 is not more cloud than 0.5";
    EXPECT_GT(s09, s02 + 0.1) << "coverage barely changes the sky";
    EXPECT_GT(sTop, 0.05) << "no clouds visible from above";

    // GPU ms of the Composite stage (it records the cloud march). The
    // difference to the clouds-off frame is the cloud cost.
    const auto& t = run.timings;
    std::cout << "[clouds] Composite GPU ms (samples): off "
              << (t[0].samples ? t[0].composite / t[0].samples : 0.0f) << " ("
              << t[0].samples << "), 0.2 "
              << (t[1].samples ? t[1].composite / t[1].samples : 0.0f) << " ("
              << t[1].samples << "), 0.5 "
              << (t[2].samples ? t[2].composite / t[2].samples : 0.0f) << " ("
              << t[2].samples << "), 0.9 "
              << (t[3].samples ? t[3].composite / t[3].samples : 0.0f) << " ("
              << t[3].samples << ")\n";
}

TEST(Atmosphere, CloudRegionsDifferInOneSky)
{
    constexpr std::uint32_t size = 512;

    // Where the zones project, at the layer height. The windows are centred
    // on those pixels.
    double     cxClear = 0, cyClear = 0, cxCloudy = 0, cyCloudy = 0;
    const bool clearOk = Project(
        kSkyEye, kSkyTarget, fra::Vec3(0.0f, 1.0f, 0.0f), 1.0472f, size,
        fra::Vec3(kClearZoneCenter.x, kProjectHeight, kClearZoneCenter.y),
        cxClear, cyClear);
    const bool cloudyOk = Project(
        kSkyEye, kSkyTarget, fra::Vec3(0.0f, 1.0f, 0.0f), 1.0472f, size,
        fra::Vec3(kCloudyZoneCenter.x, kProjectHeight, kCloudyZoneCenter.y),
        cxCloudy, cyCloudy);
    ASSERT_TRUE(clearOk && cloudyOk);
    ASSERT_GT(cxClear, 0.0);
    ASSERT_LT(cxClear, size);
    ASSERT_GT(cxCloudy, 0.0);
    ASSERT_LT(cxCloudy, size);
    std::cout << "[regions] clear zone at pixel (" << cxClear << ", " << cyClear
              << "), cloudy zone at (" << cxCloudy << ", " << cyCloudy << ")\n";
    const Window wClear  = WindowAt(cxClear, cyClear, 48);
    const Window wCloudy = WindowAt(cxCloudy, cyCloudy, 48);

    const auto clearZone  = Zone(kClearZoneCenter, 0.0f);
    const auto cloudyZone = Zone(kCloudyZoneCenter, 0.9f);

    const auto run = RunShots(
        ConfigureSky, nullptr,
        {
            SkyShot({ false, 0.0f }),                // 0 clouds off: reference
            SkyShot({ true, 0.9f }),                 // 1 overcast, no zones
            SkyShot({ true, 0.9f, { clearZone } }),  // 2 overcast, clear zone
            SkyShot({ true, 0.2f }),                 // 3 sparse, no zones
            SkyShot({ true, 0.2f, { cloudyZone } }), // 4 sparse, cloudy zone
            SkyShot({ true, 0.5f, { clearZone, cloudyZone } }), // 5 both
        },
        size, false);

    ASSERT_TRUE(run.error.empty()) << run.error;
    ASSERT_EQ(run.images.size(), 6u);
    const auto& off       = run.images[0];
    const auto& overcast  = run.images[1];
    const auto& overClear = run.images[2];
    const auto& sparse    = run.images[3];
    const auto& sparseCl  = run.images[4];
    const auto& both      = run.images[5];

    MaybeSavePng("regions_off.png", off);
    MaybeSavePng("regions_overcast.png", overcast);
    MaybeSavePng("regions_overcast_clear_zone.png", overClear);
    MaybeSavePng("regions_sparse.png", sparse);
    MaybeSavePng("regions_sparse_cloudy_zone.png", sparseCl);
    MaybeSavePng("regions_both_zones_g05.png", both);
    MaybeSavePng("regions_diff_clear_zone.png", DiffImage(overcast, overClear));

    const double overcastClearWin =
        ChangedShare(off, overcast, wClear.x0, wClear.y0, wClear.x1, wClear.y1);
    const double clearZoneWin = ChangedShare(
        off, overClear, wClear.x0, wClear.y0, wClear.x1, wClear.y1);
    const double sparseCloudyWin = ChangedShare(
        off, sparse, wCloudy.x0, wCloudy.y0, wCloudy.x1, wCloudy.y1);
    const double cloudyZoneWin = ChangedShare(
        off, sparseCl, wCloudy.x0, wCloudy.y0, wCloudy.x1, wCloudy.y1);
    const double bothClear =
        ChangedShare(off, both, wClear.x0, wClear.y0, wClear.x1, wClear.y1);
    const double bothCloudy =
        ChangedShare(off, both, wCloudy.x0, wCloudy.y0, wCloudy.x1, wCloudy.y1);
    std::cout << "[regions] changed share vs off, clear window: overcast "
              << overcastClearWin << ", with clear zone " << clearZoneWin
              << ", both-zones frame " << bothClear << "\n";
    std::cout << "[regions] changed share vs off, cloudy window: sparse "
              << sparseCloudyWin << ", with cloudy zone " << cloudyZoneWin
              << ", both-zones frame " << bothCloudy << "\n";

    // The clear zone takes the overcast sky out; the cloudy zone puts cloud
    // into a sparse sky.
    EXPECT_GT(overcastClearWin, 0.5)
        << "overcast sky missing in the zone window";
    EXPECT_LT(clearZoneWin, 0.1) << "clear zone is not clear";
    EXPECT_GT(cloudyZoneWin, sparseCloudyWin + 0.3)
        << "cloudy zone adds no cloud";
    // Same sky, two zones: the two windows differ clearly.
    EXPECT_LT(bothClear, bothCloudy - 0.3)
        << "the zones do not differ in one sky";
}

// Geometry past the sky fade must be indistinguishable from empty sky, clouds
// and fog included. It used to cut a flat silhouette out of the clouds.
TEST(Atmosphere, FadedGeometryLeavesNoHoleInTheClouds)
{
    fra::MeshHandle     wall;
    fra::MaterialHandle wallMaterial;

    auto shot = [&](const bool withWall, const bool fogOn) -> ShotFn {
        return [&, withWall, fogOn](ShotApp& app) {
            app.View(fra::Vec3(0.0f, 2.0f, 0.0f),
                     fra::Vec3(0.0f, 3.8f, -10.0f));
            app.Gfx().SetFog(fogOn);
            if (withWall)
                app.Geometry().Add(Quad(wall, wallMaterial));
            ApplyClouds(app, true, 0.9f);
        };
    };

    const auto run = RunShots(
        [](fra::EngineOptionsBuilder& options) {
            fra::FogSettings fog;
            fog.density       = 0.002f;
            fog.heightFalloff = 0.09f;
            fog.distanceStart = 50.0f;
            fog.color         = fra::Vec3(1.0f);
            fog.skyFadeStart  = 20.0f;
            fog.skyFadeEnd    = 60.0f;
            options.SetTitle("Freya atmosphere fog")
                .SetIblIntensity(0.0f)
                .SetAmbient(fra::Vec3(1.0f), 0.6f)
                .SetSkyMode(fra::SkyMode::Procedural)
                .SetSkySun(fra::Vec3(0.4f, 0.5f, 0.3f), 1.0f)
                .SetFogSettings(fog);
        },
        [&](ShotApp& app) {
            // 100 m away, beyond skyFadeEnd, reaching well above the horizon.
            wall         = CreateWall(app.Meshes(), 0.0f, 40.0f, -100.0f);
            wallMaterial = fra::MaterialBuilder(app.Materials())
                               .SetAlbedoFactor({ 0.1f, 0.2f, 0.1f, 1.0f })
                               .Build();
        },
        { shot(false, true), shot(true, true), shot(false, false) });

    ASSERT_TRUE(run.error.empty()) << run.error;
    ASSERT_EQ(run.images.size(), 3u);
    MaybeSavePng("atmosphere_fog.png", run.images[1]);

    const auto hole = Compare(run.images[0], run.images[1], 0, kSize);
    std::cout << "[fog] sky vs faded wall: max " << hole.max << ", mean "
              << hole.mean << "\n";
    EXPECT_LE(hole.max, 8);

    // The fog reaches the sky near the horizon too.
    const auto fogged = Compare(run.images[0], run.images[2], kSize / 2, kSize);
    EXPECT_GT(fogged.differing, 0u) << "fog did not change the sky";
}
