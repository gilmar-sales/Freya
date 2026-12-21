#include <Freya/Advanced.hpp>
#include <Freya/Freya.hpp>
#include <Freya/Math/Math.hpp>

#include "Freya/Builders/BufferBuilder.hpp"
#include "Freya/Core/Frame/RenderFrameContext.hpp"
#include "Freya/Core/Lighting/VolumetricMath.hpp"
#include "Freya/Core/Passes/VolumetricPass.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <exception>
#include <string>

namespace
{
    using Clock = std::chrono::steady_clock;

    /// Constant extinction: heightFalloff 0 makes the medium uniform.
    constexpr float kDensity     = 0.05f;
    constexpr float kMaxDistance = 40.0f;
    /// Probe buffers per frame slot; must cover the renderer's frameCount.
    constexpr std::uint32_t kProbeSlots = 8;
    /// One rgba16f texel per slice.
    constexpr std::uint64_t kColumnBytes =
        std::uint64_t(fra::kVolumetricSlices) * 4 * sizeof(std::uint16_t);

    struct VolumetricProbeState
    {
        std::string error;
        /// Frames the probe ran for.
        unsigned framesProbed = 0;
        /// Frames whose column was read back and compared.
        unsigned columnsChecked = 0;
        /// Frames where the volume or its readback buffer was missing.
        unsigned framesWithoutVolume = 0;
        /// Largest absolute difference against the analytic model.
        float maxError = 0.0f;
    };

    /// IEEE 754 binary16 to binary32.
    float HalfToFloat(const std::uint16_t half)
    {
        const std::uint32_t sign     = (half >> 15) & 1u;
        const std::uint32_t exponent = (half >> 10) & 0x1Fu;
        const std::uint32_t mantissa = half & 0x3FFu;

        float value = 0.0f;
        if (exponent == 0)
            value = std::ldexp(static_cast<float>(mantissa), -24);
        else if (exponent == 31)
            value = mantissa != 0 ? NAN : INFINITY;
        else
            value = std::ldexp(static_cast<float>(mantissa | 0x400u),
                               static_cast<int>(exponent) - 25);
        return sign != 0 ? -value : value;
    }

    /// Copies one froxel column of the frame's volume into a host buffer and
    /// compares it with the analytic transmittance of a uniform medium.
    class VolumetricProbeStage final : public fra::IFrameStage
    {
      public:
        VolumetricProbeStage(VolumetricProbeState&        state,
                             const skr::Arc<fra::Device>& device) :
            mState(state)
        {
            for (auto& buffer : mReadback)
            {
                fra::BufferBuilder builder(device);
                buffer = builder.SetSize(kColumnBytes)
                             .SetUsage(fra::BufferUsage::Readback)
                             .Build();
            }
        }

        const char* Name() const override { return "VolumetricProbe"; }

        void Execute(fra::StageContext& ctx) override
        {
            auto& frame = static_cast<fra::RenderFrameContext&>(ctx);
            ++mState.framesProbed;

            if (!frame.volumetric || !*frame.volumetric ||
                frame.frameIndex >= kProbeSlots)
            {
                ++mState.framesWithoutVolume;
                return;
            }
            auto& volumetric = **frame.volumetric;
            auto  image      = volumetric.GetOutputImage(frame.frameIndex);
            auto& buffer     = mReadback[frame.frameIndex];
            if (!image || !buffer)
            {
                ++mState.framesWithoutVolume;
                return;
            }

            // This slot's buffer was written by a frame the CPU has already
            // waited for, so the copy from frameCount frames ago is complete.
            if (mWritten[frame.frameIndex])
                readColumn(*buffer);

            // Copy the column at the centre of the grid. The volume is in
            // GENERAL, so it can be read by the transfer right away.
            const auto commandBuffer = frame.commandPool->GetCommandBuffer();
            const auto color =
                vk::ImageSubresourceRange()
                    .setAspectMask(vk::ImageAspectFlagBits::eColor)
                    .setBaseMipLevel(0)
                    .setLevelCount(1)
                    .setBaseArrayLayer(0)
                    .setLayerCount(1);

            auto toTransfer =
                vk::ImageMemoryBarrier()
                    .setOldLayout(vk::ImageLayout::eGeneral)
                    .setNewLayout(vk::ImageLayout::eGeneral)
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setImage(image->GetImage())
                    .setSubresourceRange(color)
                    .setSrcAccessMask(vk::AccessFlagBits::eShaderWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eTransferRead);
            commandBuffer.pipelineBarrier(
                vk::PipelineStageFlagBits::eComputeShader,
                vk::PipelineStageFlagBits::eTransfer, {}, 0, nullptr, 0,
                nullptr, 1, &toTransfer);

            // The centre of the grid: rays near the edge are inclined, and
            // the analytic model assumes the view-aligned depth.
            const auto grid   = volumetric.GetGridSize();
            const auto column = grid.x / 2;
            const auto row    = grid.y / 2;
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
                    .setImageOffset(
                        vk::Offset3D(static_cast<std::int32_t>(column),
                                     static_cast<std::int32_t>(row), 0))
                    .setImageExtent(vk::Extent3D(1, 1, fra::kVolumetricSlices));
            commandBuffer.copyImageToBuffer(
                image->GetImage(), vk::ImageLayout::eGeneral, buffer->Get(),
                region);

            auto toHost =
                vk::BufferMemoryBarrier()
                    .setSrcQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setDstQueueFamilyIndex(vk::QueueFamilyIgnored)
                    .setBuffer(buffer->Get())
                    .setOffset(0)
                    .setSize(VK_WHOLE_SIZE)
                    .setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                    .setDstAccessMask(vk::AccessFlagBits::eHostRead);
            commandBuffer.pipelineBarrier(vk::PipelineStageFlagBits::eTransfer,
                                          vk::PipelineStageFlagBits::eHost, {},
                                          0, nullptr, 1, &toHost, 0, nullptr);

            mWritten[frame.frameIndex] = true;
        }

      private:
        /// Compares the stored column with the closed form. Slice k ends at
        /// depth D(k + 1), so its alpha is exp(-sigma (D - near)) and its
        /// rgb is the in-scatter 1 - alpha (white ambient, strength 1).
        void readColumn(fra::Buffer& buffer)
        {
            if (!buffer.GetMapped())
            {
                ++mState.framesWithoutVolume;
                return;
            }
            buffer.InvalidateForHostRead();
            const auto* texels =
                static_cast<const std::uint16_t*>(buffer.GetMapped());

            const float nearZ = fra::kVolumetricNear;
            const float farZ  = fra::VolumetricFarDepth(kMaxDistance);
            float       error = 0.0f;
            for (std::uint32_t k = 0; k < fra::kVolumetricSlices; ++k)
            {
                const float depth = fra::VolumetricDepthAtSlice(
                    static_cast<float>(k + 1), nearZ, farZ,
                    fra::kVolumetricSlices);
                const float transmittance =
                    std::exp(-kDensity * (depth - nearZ));

                const std::uint16_t* texel     = texels + 4 * k;
                const float          inscatter = HalfToFloat(texel[0]);
                const float          alpha     = HalfToFloat(texel[3]);
                error = std::max(error, std::abs(alpha - transmittance));
                error = std::max(error,
                                 std::abs(inscatter - (1.0f - transmittance)));
            }
            ++mState.columnsChecked;
            mState.maxError = std::max(mState.maxError, error);
        }

        VolumetricProbeState&                          mState;
        std::array<skr::Arc<fra::Buffer>, kProbeSlots> mReadback {};
        std::array<bool, kProbeSlots>                  mWritten {};
    };

    VolumetricProbeState* gVolumetricState = nullptr;

    class VolumetricApp final : public fra::AbstractApplication
    {
      public:
        explicit VolumetricApp(const skr::Arc<skr::ServiceProvider>& services) :
            AbstractApplication(services)
        {
        }

        void StartUp() override
        {
            const auto device =
                GetMainServiceProvider()->GetService<fra::Device>();
            if (!fra::RendererAdvanced(*mRenderer)
                     .InsertFrameStage(
                         // After the volume compute, before lighting reads it.
                         "Lighting",
                         skr::MakeArc<VolumetricProbeStage>(
                             *gVolumetricState, device)))
                gVolumetricState->error = "Failed to insert probe stage";
            mStart = Clock::now();
        }

        void Update() override
        {
            auto&      state = *gVolumetricState;
            const auto elapsed =
                std::chrono::duration<double>(Clock::now() - mStart).count();
            if (!state.error.empty() || state.framesProbed >= kMaxFrames ||
                elapsed > kMaxSeconds || state.columnsChecked >= 32)
            {
                mWindow->Close();
                return;
            }

            // Every application sets the camera each frame. That also writes
            // the frame's light header, which the volume compute reads.
            mRenderer->UpdateCamera(
                fra::Vec3(0.0f, 0.0f, 5.0f), fra::Vec3(0.0f),
                fra::Vec3(0.0f, 1.0f, 0.0f));
            mRenderer->BeginFrame();
            mScene.Upload(*mRenderer);
            mRenderer->EndFrame();
        }

      private:
        static constexpr unsigned kMaxFrames  = 2000;
        static constexpr double   kMaxSeconds = 30.0;

        fra::Scene        mScene;
        Clock::time_point mStart {};
    };
} // namespace

// A uniform medium with white ambient in-scatter and no lights has the closed
// form T(z) = exp(-sigma (z - near)) and in-scatter 1 - T(z). The volume's
// stored column must match both at every slice boundary.
TEST(VolumetricFog, ConstantDensityMatchesExponentialTransmittance)
{
    VolumetricProbeState state;
    gVolumetricState = &state;
    try
    {
        const auto app =
            skr::ApplicationBuilder()
                .WithExtension<fra::FreyaExtension>(
                    [](fra::FreyaExtension freya) {
                        freya.WithOptions(
                            [](fra::EngineOptionsBuilder& options) {
                                options.SetShaderRoot(FREYA_SHADER_ROOT);
                                fra::VolumetricFogSettings settings;
                                settings.density         = kDensity;
                                settings.heightFalloff   = 0.0f;
                                settings.baseHeight      = 0.0f;
                                settings.maxDistance     = kMaxDistance;
                                settings.anisotropy      = 0.0f;
                                settings.sunStrength     = 0.0f;
                                settings.ambientStrength = 1.0f;
                                settings.ambientColor    = fra::Vec3(1.0f);

                                options.SetTitle("Freya volumetric fog")
                                    .SetWidth(256)
                                    .SetHeight(256)
                                    .SetVSync(false)
                                    .SetVolumetricFogSettings(settings)
                                    .SetEnableVolumetricFog(true);
                            });
                    })
                .Build<VolumetricApp>();
        app->Run();
    }
    catch (const std::exception& error)
    {
        state.error = error.what();
    }
    gVolumetricState = nullptr;

    EXPECT_TRUE(state.error.empty()) << state.error;
    EXPECT_EQ(state.framesWithoutVolume, 0u);
    EXPECT_GT(state.columnsChecked, 0u);
    EXPECT_LT(state.maxError, 0.01f);
}
