#include "Freya/Compute/ComputeHost.hpp"

#include "Freya/Asset/ShaderLibrary.hpp"
#include "Freya/Asset/TexturePool.hpp"
#include "Freya/Builders/ComputePipelineBuilder.hpp"
#include "Freya/EngineOptions.hpp"

#include <filesystem>
#include <ranges>

namespace FREYA_NAMESPACE
{
    ComputeHost::ComputeHost(const skr::Arc<Device>&               device,
                             const skr::Arc<skr::ServiceProvider>& services,
                             std::uint32_t                         frameCount) :
        mDevice(device), mLibrary(services->GetService<ShaderLibrary>()),
        mTextures(services->GetService<TexturePool>()),
        mLogger(services->GetService<skr::Logger<ComputeHost>>()),
        mLimits(device->GetPhysicalDevice()->Get().getProperties().limits),
        mRoot(services->GetService<EngineOptions>()->shaderRoot),
        mFrames(frameCount)
    {
    }

    skr::Arc<ComputeHost> ComputeHost::Lock(
        const skr::WeakArc<ComputeHost>& host)
    {
        auto owner = host.lock();
        if (!owner || owner->mDevice->IsLost())
            throw std::logic_error("Compute renderer is no longer active");
        return owner;
    }

    skr::Arc<ComputeProgram> ComputeHost::Program(const ComputeShaderDesc& desc)
    {
        namespace fs = std::filesystem;
        if (desc.shader.empty())
            throw std::invalid_argument("Missing compute shader path");

        const auto key    = (fs::path(mRoot) / desc.shader).generic_string();
        auto&      cached = mPrograms[key];
        if (auto existing = cached.lock())
            return existing;

        auto program  = skr::MakeArc<ComputeProgram>();
        program->host = shared_from_this();
        program->path = key;
        program->name = desc.name.empty() ? key : desc.name;
        build(*program);
        cached = program;
        return program;
    }

    void ComputeHost::build(ComputeProgram& program)
    {
        auto code = mLibrary->Load(program.path);
        if (code.empty())
            throw std::runtime_error("Cannot load " + program.path);
        if (program.pipeline && program.pipeline->code == code)
            return;

        ComputePipelineBuilder builder(mDevice, mLimits);
        auto next = builder.Build(program.name, std::move(code));
        if (program.pipeline && next->layout != program.pipeline->layout)
            throw std::invalid_argument("Compute binding layout changed");

        program.pipeline = std::move(next);
        ++mStats.pipelinesCreated;
    }

    void ComputeHost::Reload()
    {
        for (auto& [path, cached] : mPrograms)
        {
            auto program = cached.lock();
            if (!program)
                continue;
            try
            {
                build(*program);
            }
            catch (const vk::DeviceLostError&)
            {
                throw;
            }
            catch (const std::exception& error)
            {
                mLogger->LogError("Keeping previous pipeline for {}: {}", path,
                                  error.what());
            }
        }
    }

    skr::Arc<ComputeImage> ComputeHost::Adopt(
        const skr::Arc<ComputeImage::Storage>& storage)
    {
        storage->host = shared_from_this();

        ComputeCommand command;
        command.record = [storage](const vk::CommandBuffer cmd) {
            const vk::ImageSubresourceRange range(
                vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
            const vk::Image image = storage->image.image;
            using Stage           = vk::PipelineStageFlagBits;
            using Layout          = vk::ImageLayout;

            vk::ImageMemoryBarrier barrier(
                {}, vk::AccessFlagBits::eTransferWrite, Layout::eUndefined,
                Layout::eTransferDstOptimal, VK_QUEUE_FAMILY_IGNORED,
                VK_QUEUE_FAMILY_IGNORED, image, range);
            cmd.pipelineBarrier(Stage::eTopOfPipe, Stage::eTransfer, {}, {}, {},
                                barrier);
            cmd.clearColorImage(image, Layout::eTransferDstOptimal,
                                vk::ClearColorValue(), range);

            barrier.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite)
                .setDstAccessMask(vk::AccessFlagBits::eShaderRead)
                .setOldLayout(Layout::eTransferDstOptimal)
                .setNewLayout(Layout::eShaderReadOnlyOptimal);
            cmd.pipelineBarrier(Stage::eTransfer, Stage::eAllCommands, {}, {},
                                {}, barrier);
        };
        mSetup.push_back(std::move(command));
        return skr::MakeArc<ComputeImage>(storage);
    }

    void ComputeHost::Enqueue(ComputeStage stage, ComputeCommand command)
    {
        mPending[stage].push_back(std::move(command));
    }

    void ComputeHost::Enqueue(ComputeStage stage, ComputeCommands commands)
    {
        mPending[stage].append_range(std::views::as_rvalue(commands));
    }

    void ComputeHost::record(vk::CommandBuffer      cmd,
                             const ComputeCommands& commands)
    {
        // Buffers may alternate between storage, indirect and transfer usage.
        // Include earlier frames on the same graphics queue in the dependency.
        constexpr auto stages = vk::PipelineStageFlagBits::eAllCommands;
        constexpr auto write  = vk::AccessFlagBits::eMemoryWrite;
        constexpr vk::MemoryBarrier barrier(
            write, write | vk::AccessFlagBits::eMemoryRead);
        for (const auto& command : commands)
        {
            cmd.pipelineBarrier(stages, stages, {}, barrier, {}, {});
            command.record(cmd);
            if (command.dispatch)
                ++mStats.dispatchesRecorded;
        }
        // Make the results visible to the rest of the frame.
        cmd.pipelineBarrier(stages, stages, {}, barrier, {}, {});
    }

    void ComputeHost::Record(const ComputeStage      stage,
                             const vk::CommandBuffer cmd,
                             const std::uint32_t     slot)
    {
        auto& pending = mPending[stage];
        if (mSetup.empty() && pending.empty())
            return;

        auto& frame = mFrames.at(slot);
        for (auto* commands : { &mSetup, &pending })
        {
            record(cmd, *commands);
            frame.commands.append_range(std::views::as_rvalue(*commands));
            commands->clear();
        }
    }

    void ComputeHost::Submitted(std::uint32_t slot)
    {
        mFrames.at(slot).submitted = true;
    }

    void ComputeHost::Collect(std::uint32_t slot)
    {
        // A recording abandoned before Present has no valid readback data.
        auto frame = std::exchange(mFrames.at(slot), Frame {});
        if (frame.submitted)
            for (auto& command : frame.commands)
                if (command.complete)
                    command.complete();
    }

    void ComputeHost::Flush()
    {
        ComputeCommands commands = std::exchange(mSetup, {});
        for (auto& [stage, pending] : std::exchange(mPending, {}))
            commands.append_range(std::views::as_rvalue(pending));
        if (commands.empty())
            return;

        const auto device = mDevice->Get();
        const auto family =
            mDevice->GetQueueFamilyIndices().graphicsFamily.value();
        auto pool = device.createCommandPoolUnique(
            { vk::CommandPoolCreateFlagBits::eTransient, family });
        const auto cmd = device
                             .allocateCommandBuffers(
                                 { *pool, vk::CommandBufferLevel::ePrimary, 1 })
                             .front();

        cmd.begin({ vk::CommandBufferUsageFlagBits::eOneTimeSubmit });
        record(cmd, commands);
        cmd.end();
        mDevice->SubmitAndWait(mDevice->GetGraphicsQueue(),
                               vk::SubmitInfo().setCommandBuffers(cmd));

        for (auto& command : commands)
            if (command.complete)
                command.complete();
    }
} // namespace FREYA_NAMESPACE
