#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>
#include <Freya/Math/Math.hpp>

#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Core/Frame/RenderFrameContext.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    using Clock = std::chrono::steady_clock;

    /// Requested window size. The render target is larger on a scaled
    /// display, so the probe reads whatever extent the renderer uses.
    constexpr std::uint32_t kSize = 256;
    /// Probe call whose frame is copied. Earlier frames let the renderer warm
    /// up its per-slot resources.
    constexpr std::uint32_t kCaptureCall = 4;
    constexpr unsigned      kMaxFrames   = 120;
    constexpr double        kMaxSeconds  = 30.0;

    struct SsrProbeState
    {
        std::string error;
        /// The scene was copied and read back.
        bool captured = false;
        /// Brightest linear channel in the lower half of the image. That is the
        /// mirror floor, which shows nothing but the reflected emitter.
        float floorMax = 0.0f;
        /// Floor texels brighter than 1 (the emitter is at 20).
        unsigned floorBright = 0;
        /// Brightest texel above the horizon: the emitter itself, seen
        /// directly. Checks the emitter is in view at all.
        float topMax = 0.0f;
    };

    /// B10G11R11_UFLOAT field: E5M6 (11 bit) or E5M5 (10 bit), no sign.
    float UnsignedFloat(const std::uint32_t bits, const int mantissaBits)
    {
        const std::uint32_t mantissaMask = (1u << mantissaBits) - 1u;
        const std::uint32_t exponent     = bits >> mantissaBits;
        const std::uint32_t mantissa     = bits & mantissaMask;
        const float         scale = static_cast<float>(1u << mantissaBits);
        if (exponent == 0)
            return std::ldexp(static_cast<float>(mantissa), -14 - mantissaBits);
        return std::ldexp(1.0f + static_cast<float>(mantissa) / scale,
                          static_cast<int>(exponent) - 15);
    }

    /// Packing of VK_FORMAT_B10G11R11_UFLOAT_PACK32: R in bits 0..10, G in
    /// 11..21, B in 22..31.
    float MaxChannel(const std::uint32_t word)
    {
        const float r = UnsignedFloat(word & 0x7FFu, 6);
        const float g = UnsignedFloat((word >> 11) & 0x7FFu, 6);
        const float b = UnsignedFloat(word >> 22, 5);
        return std::max(r, std::max(g, b));
    }

    /// Copies the lit scene after the SSR stage and reads the floor texels.
    class SsrProbeStage final : public fra::IFrameStage
    {
      public:
        SsrProbeStage(SsrProbeState&               state,
                      const skr::Arc<fra::Device>& device) :
            mState(state), mDevice(device)
        {
        }

        const char* Name() const override { return "SsrProbe"; }

        void Execute(fra::StageContext& ctx) override
        {
            auto& frame = static_cast<fra::RenderFrameContext&>(ctx);
            ++mCalls;

            if (mState.captured || !mState.error.empty())
                return;

            // A slot's copy is complete once the renderer comes back to that
            // slot, because the CPU has waited on its fence by then.
            if (mPending && frame.frameIndex == mPendingSlot &&
                mCalls > kCaptureCall)
            {
                readPixels(*mReadback[mPendingSlot]);
                mPending = false;
                return;
            }
            if (mPending || mCalls != kCaptureCall || !frame.deferred ||
                !*frame.deferred || frame.frameIndex >= mReadback.size())
                return;

            auto scene =
                (*frame.deferred)->GetSceneColorImage(frame.frameIndex);
            if (!scene)
                return;
            mExtent = vk::Extent2D { frame.renderExtent.width,
                                     frame.renderExtent.height };
            fra::BufferBuilder builder(mDevice);
            mReadback[frame.frameIndex] =
                builder
                    .SetSize(std::uint64_t(mExtent.width) * mExtent.height * 4)
                    .SetUsage(fra::BufferUsage::Readback)
                    .Build();
            recordCopy(frame, *scene, *mReadback[frame.frameIndex]);
            mPending     = true;
            mPendingSlot = frame.frameIndex;
        }

      private:
        void recordCopy(fra::RenderFrameContext& frame, fra::Image& scene,
                        fra::Buffer& buffer)
        {
            const auto commandBuffer = frame.commandPool->GetCommandBuffer();
            const auto color =
                vk::ImageSubresourceRange()
                    .setAspectMask(vk::ImageAspectFlagBits::eColor)
                    .setBaseMipLevel(0)
                    .setLevelCount(1)
                    .setBaseArrayLayer(0)
                    .setLayerCount(1);

            // The scene is ShaderReadOnly after the lighting pass.
            auto toTransfer =
                vk::ImageMemoryBarrier()
                    .setOldLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                    .setNewLayout(vk::ImageLayout::eTransferSrcOptimal)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setImage(scene.GetImage())
                    .setSubresourceRange(color)
                    .setSrcAccessMask(vk::AccessFlagBits::eShaderRead)
                    .setDstAccessMask(vk::AccessFlagBits::eTransferRead);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eFragmentShader |
                    vk::PipelineStageFlagBits::eComputeShader,
                vk::PipelineStageFlagBits::eTransfer, {}, 0, nullptr, 0,
                nullptr, 1, &toTransfer);

            const auto region =
                vk::BufferImageCopy()
                    .setBufferOffset(0)
                    .setBufferRowLength(0)
                    .setBufferImageHeight(0)
                    .setImageSubresource(
                        vk::ImageSubresourceLayers()
                            .setAspectMask(vk::ImageAspectFlagBits::eColor)
                            .setMipLevel(0)
                            .setBaseArrayLayer(0)
                            .setLayerCount(1))
                    .setImageOffset(vk::Offset3D(0, 0, 0))
                    .setImageExtent(
                        vk::Extent3D(mExtent.width, mExtent.height, 1));
            commandBuffer.copyImageToBuffer(
                scene.GetImage(), vk::ImageLayout::eTransferSrcOptimal,
                buffer.Get(), region);

            auto toShader =
                vk::ImageMemoryBarrier()
                    .setOldLayout(vk::ImageLayout::eTransferSrcOptimal)
                    .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setImage(scene.GetImage())
                    .setSubresourceRange(color)
                    .setSrcAccessMask(vk::AccessFlagBits::eTransferRead)
                    .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eTransfer,
                vk::PipelineStageFlagBits::eFragmentShader |
                    vk::PipelineStageFlagBits::eComputeShader,
                {}, 0, nullptr, 0, nullptr, 1, &toShader);

            auto toHost =
                vk::BufferMemoryBarrier()
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setBuffer(buffer.Get())
                    .setOffset(0)
                    .setSize(VK_WHOLE_SIZE)
                    .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eHostRead);
            commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                          vk::PipelineStageFlagBits::eHost, {},
                                          0, nullptr, 1, &toHost, 0, nullptr);
        }

        void readPixels(fra::Buffer& buffer)
        {
            if (!buffer.GetMapped())
            {
                mState.error = "readback buffer is not mapped";
                return;
            }
            buffer.InvalidateForHostRead();
            const auto* words =
                static_cast<const std::uint32_t*>(buffer.GetMapped());

            for (std::uint32_t y = 0; y < mExtent.height; ++y)
            {
                for (std::uint32_t x = 0; x < mExtent.width; ++x)
                {
                    const float v = MaxChannel(words[y * mExtent.width + x]);
                    if (y < mExtent.height / 2)
                    {
                        mState.topMax = std::max(mState.topMax, v);
                        continue;
                    }
                    mState.floorMax = std::max(mState.floorMax, v);
                    if (v > 1.0f)
                        ++mState.floorBright;
                }
            }
            mState.captured = true;
        }

        SsrProbeState&                       mState;
        skr::Arc<fra::Device>                mDevice;
        vk::Extent2D                         mExtent {};
        std::array<skr::Arc<fra::Buffer>, 3> mReadback {};
        std::uint32_t                        mCalls       = 0;
        bool                                 mPending     = false;
        std::uint32_t                        mPendingSlot = 0;
    };

    /// Two-sided quad, so it is visible from both sides whatever the winding.
    std::vector<std::uint32_t> TwoSidedQuad()
    {
        return { 0, 1, 2, 0, 2, 3, 0, 2, 1, 0, 3, 2 };
    }

    fra::MeshHandle CreateQuad(fra::MeshPool& pool, float halfSize, float y,
                               fra::Vec3 normal)
    {
        const fra::Vec3 corners[4] = {
            { -halfSize, y, -halfSize },
            { halfSize, y, -halfSize },
            { halfSize, y, halfSize },
            { -halfSize, y, halfSize },
        };
        std::vector<fra::Vertex> verts(4);
        for (int i = 0; i < 4; ++i)
        {
            verts[i].position = corners[i];
            verts[i].color    = fra::Vec3(1.0f);
            verts[i].normal   = normal;
            verts[i].tangent  = fra::Vec3(1.0f, 0.0f, 0.0f);
        }
        return pool.CreateMesh(verts, TwoSidedQuad());
    }

    SsrProbeState* gSsrState = nullptr;

    class SsrApp final : public fra::AbstractApplication
    {
      public:
        explicit SsrApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto device =
                GetMainServiceProvider()->GetService<fra::Device>();
            // The pools are root singletons: the renderer uploads what they
            // hand out, so take them from the root provider like the other
            // integration tests do.
            auto meshPool =
                GetRootServiceProvider()->GetService<fra::MeshPool>();
            auto materialPool =
                GetRootServiceProvider()->GetService<fra::MaterialPool>();
            auto texturePool =
                GetRootServiceProvider()->GetService<fra::TexturePool>();

            // Floor: a polished metal, so its reflection is a mirror.
            const auto mirror =
                fra::MaterialBuilder(materialPool)
                    .SetAlbedoFactor({ 1.f, 1.f, 1.f, 1.f })
                    .SetRoughnessFactor(0.05f)
                    .SetMetalnessFactor(1.0f)
                    .Build();

            // Emission is a texture times the factor: without an emissive
            // texture the factor is ignored, so use a 1 x 1 white one.
            const std::uint8_t white[4] = { 255, 255, 255, 255 };
            const auto         whiteTexture =
                texturePool->CreateTextureFromMemory(white, 1, 1, 4, 1);
            // Emitter: black surface, bright emission, nothing lit by it.
            const auto emitter =
                fra::MaterialBuilder(materialPool)
                    .SetAlbedoFactor({ 0.f, 0.f, 0.f, 1.f })
                    .SetRoughnessFactor(1.0f)
                    .SetMetalnessFactor(0.0f)
                    .SetEmissive(whiteTexture)
                    .SetEmissiveFactor(fra::Vec3(10.0f))
                    .Build();

            // Floor faces +Y at y = 0. The emitter sits above it at y = 2,
            // facing down, so the mirror shows it.
            fra::Scene::Instance floor {};
            floor.mesh      = CreateQuad(*meshPool, 20.0f, 0.0f, { 0, 1, 0 });
            floor.material  = mirror;
            floor.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            floor.entityId  = 1;
            mScene.Add(floor);

            fra::Scene::Instance light {};
            light.mesh      = CreateQuad(*meshPool, 4.0f, 2.0f, { 0, -1, 0 });
            light.material  = emitter;
            light.transform = fra::SceneTransform::FromMatrix(fra::Mat4(1.0f));
            light.entityId  = 2;
            mScene.Add(light);

            auto probe = skr::MakeArc<SsrProbeStage>(*gSsrState, device);
            if (!fra::RendererAdvanced(*mRenderer)
                     .InsertFrameStage("MotionBlur", probe))
                gSsrState->error = "Failed to insert probe stage";
            mStart = Clock::now();
        }

        void Update() override
        {
            auto&      state = *gSsrState;
            const auto elapsed =
                std::chrono::duration<double>(Clock::now() - mStart).count();
            if (!state.error.empty() || state.captured ||
                ++mFrames > kMaxFrames || elapsed > kMaxSeconds)
            {
                mWindow->Close();
                return;
            }

            // Camera above the floor, looking down at the mirror where the
            // emitter's reflection falls.
            mRenderer->UpdateCamera(
                fra::Vec3(0.0f, 1.0f, 6.0f), fra::Vec3(0.0f, 0.0f, 0.0f),
                fra::Vec3(0.0f, 1.0f, 0.0f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
        }

      private:
        fra::Scene        mScene;
        Clock::time_point mStart {};
        unsigned          mFrames = 0;
    };

    /// Runs the scene once with SSR on or off and returns what the probe saw.
    SsrProbeState RunScene(const bool ssr, const fra::DeferredDebugView view =
                                               fra::DeferredDebugView::None)
    {
        SsrProbeState state;
        gSsrState = &state;
        try
        {
            const auto app =
                skr::ApplicationBuilder()
                    .WithExtension<fra::FreyaExtension>(
                        [ssr, view](fra::FreyaExtension freya) {
                            freya.WithOptions(
                                [ssr,
                                 view](fra::EngineOptionsBuilder& options) {
                                    options.SetShaderRoot(FREYA_SHADER_ROOT);
                                    options.SetTitle("Freya SSR")
                                        .SetWidth(kSize)
                                        .SetHeight(kSize)
                                        .SetVSync(false)
                                        // The default is fullscreen.
                                        .SetFullscreen(false)
                                        // No IBL and no ambient: the mirror is
                                        // black unless SSR adds the emitter.
                                        .SetIblIntensity(0.0f)
                                        .SetAmbient(fra::Vec3(0.0f), 0.0f)
                                        .SetEnableSsr(ssr)
                                        .SetDeferredDebugView(view);
                                });
                        })
                    .Build<SsrApp>();
            app->Run();
        }
        catch (const std::exception& error)
        {
            state.error = error.what();
        }
        gSsrState = nullptr;
        return state;
    }
} // namespace

// A polished metal floor reflects a bright emitter only when SSR is on. With
// the IBL and ambient off, the floor is black without SSR, so every bright
// floor texel is evidence of the trace.
TEST(Ssr, MirrorFloorReflectsEmitterOnlyWhenEnabled)
{
    const auto off = RunScene(false);
    const auto on  = RunScene(true);

    ASSERT_TRUE(off.error.empty()) << off.error;
    ASSERT_TRUE(on.error.empty()) << on.error;
    ASSERT_TRUE(off.captured);
    ASSERT_TRUE(on.captured);

    EXPECT_GT(on.topMax, 2.0f) << "emitter is not in view";
    EXPECT_LT(off.floorMax, 0.05f) << "floor is lit without SSR";
    EXPECT_GT(on.floorMax, 2.0f) << "emitter is not reflected";
    EXPECT_GT(on.floorBright, 20u);
}

// The SsrRaw view keeps the reflection and removes everything else: the floor
// shows the emitter, while the emitter itself and the sky stay black. The
// SSR pass runs for this view even with RenderFlags::Ssr off.
TEST(Ssr, RawViewShowsOnlyTheReflection)
{
    const auto raw = RunScene(false, fra::DeferredDebugView::SsrRaw);

    ASSERT_TRUE(raw.error.empty()) << raw.error;
    ASSERT_TRUE(raw.captured);

    EXPECT_GT(raw.floorMax, 2.0f) << "reflection missing in the raw view";
    EXPECT_LT(raw.topMax, 0.05f) << "scene leaks into the raw view";
}
