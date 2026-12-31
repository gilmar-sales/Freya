#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>

#include "Freya/Core/Vulkan/Buffer.hpp"
#include "Freya/Internal/RendererImpl.hpp"

#include <gtest/gtest.h>

#include <cstring>
#include <exception>
#include <functional>
#include <stdexcept>
#include <string>

namespace FREYA_NAMESPACE
{
    struct RendererTestAccess
    {
        static Renderer::Impl& Get(Renderer& renderer)
        {
            return *renderer.ImplPtr();
        }
    };
} // namespace FREYA_NAMESPACE

namespace
{
    /// Runs on every Update until it returns true.
    using Script = std::function<bool(
        fra::Renderer&, const skr::Arc<skr::ServiceProvider>&, unsigned)>;

    Script*      gScript = nullptr;
    std::string* gError  = nullptr;

    class FrameSyncApp final : public fra::AbstractApplication
    {
      public:
        explicit FrameSyncApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void Update() override
        {
            if ((*gScript)(*mRenderer, GetMainServiceProvider(), ++mFrames) ||
                mFrames > 120)
                mWindow->Close();
        }

      private:
        unsigned mFrames = 0;
    };

    std::string RunScript(Script script)
    {
        std::string error;
        gScript = &script;
        gError  = &error;
        try
        {
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions(
                            [](fra::EngineOptionsBuilder& options) {
                                options.SetShaderRoot(FREYA_SHADER_ROOT);
                                options.SetTitle("Freya frame sync")
                                    .SetWidth(256)
                                    .SetHeight(256)
                                    .SetVSync(false)
                                    .SetFullscreen(false);
                            });
                    })
                .Build<FrameSyncApp>()
                ->Run();
        }
        catch (const std::exception& e)
        {
            error = e.what();
        }
        return error;
    }

    void Frame(fra::Renderer& renderer)
    {
        renderer.BeginFrame();
        renderer.EndFrame();
    }

    fra::Renderer::Impl& Impl(fra::Renderer& renderer)
    {
        return fra::RendererTestAccess::Get(renderer);
    }
    std::uint32_t Read(fra::Buffer& buffer)
    {
        buffer.InvalidateForHostRead();
        std::uint32_t value = 0;
        std::memcpy(&value, buffer.GetMapped(), sizeof(value));
        return value;
    }
} // namespace

// The fence used to be reset in BeginFrame, so the next one never returned.
TEST(FrameSync, AbandonedFrameDoesNotHangTheNextOne)
{
    unsigned done = 0;
    EXPECT_EQ(RunScript([&](fra::Renderer& r, const auto&, unsigned frame) {
                  if (frame == 3)
                      r.BeginFrame(); // never presented
                  if (frame == 5)
                  {
                      r.BeginFrame();
                      r.EndScene(); // recorded, never presented
                  }
                  Frame(r);
                  done = frame;
                  return frame == 12;
              }),
              "");
    EXPECT_EQ(done, 12u);
}

TEST(FrameSync, VSyncChangedMidFrameWaitsForTheNextFrame)
{
    bool sameDuringFrame = false, applied = false;
    EXPECT_EQ(RunScript([&](fra::Renderer& r, const auto&, unsigned frame) {
                  r.BeginFrame();
                  if (frame == 4)
                  {
                      const auto chain = Impl(r).mSwapChain.get();
                      r.SetVSync(true);
                      sameDuringFrame = Impl(r).mSwapChain.get() == chain;
                  }
                  r.EndFrame();
                  if (frame == 6)
                      applied = r.GetVSync();
                  return frame == 10;
              }),
              "");
    EXPECT_TRUE(sameDuringFrame);
    EXPECT_TRUE(applied);
}

TEST(FrameSync, QualityChangedFromTheUiCallbackWaitsForTheNextFrame)
{
    bool hadPass = false, keptPass = false, applied = false;
    EXPECT_EQ(RunScript([&](fra::Renderer& r, const auto&, unsigned frame) {
                  // The UI callback only runs with a viewport target.
                  if (frame == 1)
                      fra::Advanced(r).SetViewportTarget(128, 128);
                  r.BeginFrame();
                  r.EndFrame([&] {
                      if (frame != 4)
                          return;
                      const auto pass = Impl(r).mSsaoPass.get();
                      r.SetSsaoQuality(fra::SsaoQuality::Off);
                      hadPass  = pass != nullptr;
                      keptPass = Impl(r).mSsaoPass.get() == pass;
                  });
                  if (frame == 6)
                      applied = r.GetSsaoQuality() == fra::SsaoQuality::Off;
                  return frame == 10;
              }),
              "");
    EXPECT_TRUE(hadPass);
    EXPECT_TRUE(keptPass);
    EXPECT_TRUE(applied);
}

// Per-slot state (query results, leases, bone history) is indexed by the slot.
TEST(FrameSync, SwapChainRebuildKeepsTheFrameSlot)
{
    std::uint32_t before = 0, after = 99;
    EXPECT_EQ(RunScript([&](fra::Renderer& r, const auto&, unsigned frame) {
                  Frame(r);
                  if (frame == 5)
                  {
                      before = Impl(r).mSwapChain->GetCurrentFrameIndex();
                      r.RebuildSwapChain();
                      after = Impl(r).mSwapChain->GetCurrentFrameIndex();
                  }
                  return frame == 8;
              }),
              "");
    EXPECT_NE(before, 0u);
    EXPECT_EQ(after, before);
}

TEST(FrameSync, FramesInFlightAreIndependentOfTheImageCount)
{
    std::uint32_t slots = 0, images = 0;
    EXPECT_EQ(RunScript([&](fra::Renderer& r, const auto&, unsigned) {
                  Frame(r);
                  slots  = Impl(r).mSwapChain->GetFlightSlotCount();
                  images = static_cast<std::uint32_t>(
                      Impl(r).mSwapChain->GetFrameCount());
                  return true;
              }),
              "");
    EXPECT_EQ(slots, 2u);
    EXPECT_GE(images, 3u);
}

// A buffer every slot reads must not be written by the host mid-flight.
TEST(FrameSync, SharedBufferWritesWaitForTheFramesInFlight)
{
    skr::Arc<fra::Buffer> buffer;
    std::uint32_t         whileRecording = 0, later = 0, abandoned = 0;
    EXPECT_EQ(RunScript([&](fra::Renderer& r, const auto& sp, unsigned frame) {
                  const auto device = sp->template GetService<fra::Device>();
                  if (frame == 1)
                      buffer = Impl(r)
                                   .GetBufferBuilder()
                                   .SetUsage(fra::BufferUsage::Storage)
                                   .SetSize(sizeof(std::uint32_t))
                                   .Build();
                  const auto write = [&](const std::uint32_t value) {
                      device->Write(*buffer, &value, sizeof(value));
                  };

                  r.BeginFrame();
                  if (frame == 3)
                  {
                      buffer->Copy(&frame, sizeof(frame));
                      write(7);
                      whileRecording = Read(*buffer);
                  }
                  if (frame == 10)
                  {
                      // Recorded in a frame that is never submitted.
                      write(9);
                      r.EndScene();
                      r.BeginFrame();
                  }
                  r.EndFrame();

                  if (frame == 8)
                      later = Read(*buffer);
                  if (frame == 16)
                      abandoned = Read(*buffer);
                  if (frame != 16)
                      return false;
                  buffer.reset();
                  return true;
              }),
              "");
    EXPECT_EQ(whileRecording, 3u);
    EXPECT_EQ(later, 7u);
    EXPECT_EQ(abandoned, 9u);
}

// The newest slot submitted may still be executing: it is not to be read.
TEST(FrameSync, JointExtractOnlyReturnsRetiredFrames)
{
    bool early = true, late = false;
    EXPECT_EQ(RunScript([&](fra::Renderer& r, const auto&, unsigned frame) {
                  auto& gpu = fra::Advanced(r).GpuAnimation();
                  if (frame == 1)
                  {
                      gpu.SetEnabled(true);
                      fra::GpuSkeletonPack skeleton;
                      skeleton.jointCount  = 1;
                      skeleton.parents     = { -1 };
                      skeleton.inverseBind = { fra::Mat4(1.f) };
                      gpu.UploadSkeleton(skeleton);
                      const fra::GpuJointExtractRequest request {};
                      gpu.SetJointExtract(std::span(&request, 1));
                  }
                  r.BeginFrame();
                  fra::GpuAnimInstance instance;
                  instance.jointCount = 1;
                  gpu.UploadInstances(std::span(&instance, 1));
                  r.EndFrame();

                  fra::GpuJointExtractSample sample {};
                  std::uint32_t              count = 0;
                  const bool                 ready =
                      gpu.PollJointExtract(std::span(&sample, 1), &count);
                  if (frame == 1)
                      early = ready;
                  late = ready;
                  return frame == 6;
              }),
              "");
    EXPECT_FALSE(early);
    EXPECT_TRUE(late);
}
