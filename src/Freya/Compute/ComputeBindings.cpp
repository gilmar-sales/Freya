#include "Freya/Compute/ComputeBindings.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    namespace
    {
        using Type = vk::DescriptorType;

        void require(const bool valid, const char* message)
        {
            if (!valid)
                throw std::invalid_argument(message);
        }

        void Transition(const vk::CommandBuffer cmd, const vk::Image image,
                        const vk::ImageLayout from, const vk::ImageLayout to)
        {
            constexpr auto stages = vk::PipelineStageFlagBits::eAllCommands;
            constexpr auto write  = vk::AccessFlagBits::eMemoryWrite;
            const vk::ImageMemoryBarrier barrier(
                write, write | vk::AccessFlagBits::eMemoryRead, from, to,
                VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image,
                { vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1 });
            cmd.pipelineBarrier(stages, stages, {}, {}, {}, barrier);
        }
    } // namespace

    /// Snapshot of the bindings, alive while a command refers to it.
    class ComputeDescriptors
    {
      public:
        ComputeDescriptors(
            const skr::Arc<ComputePipeline>&                          pipeline,
            const std::map<std::uint32_t, ComputeBindings::Resource>& bound) :
            mPipeline(pipeline), mResources(bound)
        {
            const auto  device = pipeline->device->Get();
            const auto& slots  = pipeline->layout.slots;
            if (slots.empty())
                return;

            std::vector<vk::DescriptorPoolSize> sizes;
            for (const auto& slot : slots)
                sizes.emplace_back(slot.type, 1);
            mPool = device.createDescriptorPoolUnique({ {}, 1, sizes });
            mSet =
                device.allocateDescriptorSets({ *mPool, *pipeline->setLayout })
                    .front();

            for (const auto& slot : slots)
                write(slot);
        }

        void Bind(const vk::CommandBuffer       cmd,
                  const std::vector<std::byte>& constants) const
        {
            cmd.bindPipeline(vk::PipelineBindPoint::eCompute,
                             *mPipeline->pipeline);
            if (mSet)
                cmd.bindDescriptorSets(vk::PipelineBindPoint::eCompute,
                                       *mPipeline->pipelineLayout, 0, mSet, {});
            if (!constants.empty())
                cmd.pushConstants(*mPipeline->pipelineLayout,
                                  vk::ShaderStageFlagBits::eCompute, 0,
                                  static_cast<std::uint32_t>(constants.size()),
                                  constants.data());
        }

        /// Move the storage images to @p to.
        void TransitionImages(const vk::CommandBuffer cmd,
                              const vk::ImageLayout   from,
                              const vk::ImageLayout   to) const
        {
            for (const auto image : mStorageImages)
                Transition(cmd, image, from, to);
        }

        const auto& Pipeline() const { return mPipeline; }

      private:
        void write(const ComputeSlot& slot)
        {
            const auto&            resource = mResources.at(slot.binding);
            vk::WriteDescriptorSet update(mSet, slot.binding, 0, 1, slot.type);
            vk::DescriptorBufferInfo buffer;
            vk::DescriptorImageInfo  image;

            if (resource.buffer)
            {
                buffer = vk::DescriptorBufferInfo(
                    resource.buffer->buffer->Get(), 0, VK_WHOLE_SIZE);
                update.setPBufferInfo(&buffer);
            }
            else
            {
                const bool storage = slot.type == Type::eStorageImage;
                image              = vk::DescriptorImageInfo(
                    resource.image->sampler, resource.image->view,
                    storage ? vk::ImageLayout::eGeneral
                            : vk::ImageLayout::eShaderReadOnlyOptimal);
                update.setPImageInfo(&image);
                if (storage)
                    addStorageImage(resource.image->image.image);
            }
            mPipeline->device->Get().updateDescriptorSets(update, {});
        }

        void addStorageImage(const vk::Image image)
        {
            if (!std::ranges::contains(mStorageImages, image))
                mStorageImages.push_back(image);
        }

        skr::Arc<ComputePipeline>                          mPipeline;
        std::map<std::uint32_t, ComputeBindings::Resource> mResources;
        std::vector<vk::Image>                             mStorageImages;
        vk::UniqueDescriptorPool                           mPool;
        vk::DescriptorSet                                  mSet;
    };

    const ComputeSlot& ComputeBindings::slot(const std::uint32_t binding) const
    {
        const auto& slots = mProgram->pipeline->layout.slots;
        const auto  found =
            std::ranges::find(slots, binding, &ComputeSlot::binding);
        require(found != slots.end(), "The shader has no such binding");
        return *found;
    }

    void ComputeBindings::Bind(const std::uint32_t     binding,
                               const ComputeRawBuffer& buffer)
    {
        const auto& target = slot(binding);
        require(target.type == Type::eStorageBuffer ||
                    target.type == Type::eUniformBuffer,
                "The binding does not take a buffer");

        const auto  host   = ComputeHost::Lock(mProgram->host);
        const auto& limits = host->Limits();
        require(buffer.SizeBytes() <= (target.type == Type::eUniformBuffer
                                           ? limits.maxUniformBufferRange
                                           : limits.maxStorageBufferRange),
                "Buffer is too large for this binding");

        mResources[binding] = Resource { .buffer = buffer.mStorage };
        mDescriptors.reset();
    }

    void ComputeBindings::Bind(const std::uint32_t binding,
                               const ComputeImage& image)
    {
        const auto& target  = slot(binding);
        const auto& storage = *image.mStorage;
        require(target.type == Type::eStorageImage ||
                    target.type == Type::eCombinedImageSampler,
                "The binding does not take an image");
        require(target.volume == storage.volume,
                "Image dimension does not match the shader");
        require(target.type != Type::eStorageImage ||
                    target.imageFormat == storage.format,
                "Image format does not match the shader");

        mResources[binding] = Resource { .image = image.mStorage };
        mDescriptors.reset();
    }

    void ComputeBindings::SetConstants(const std::span<const std::byte> data)
    {
        const auto size = mProgram->pipeline->layout.constantsSize;
        // A C++ struct may end with padding the GLSL block does not have.
        require(size > 0 && data.size() >= size && data.size() - size < 16,
                "Constants do not match the push constant block");
        mConstants.assign(data.begin(), data.begin() + size);
    }

    skr::Arc<ComputeDescriptors> ComputeBindings::descriptors()
    {
        const auto& pipeline = mProgram->pipeline;
        if (mDescriptors && mDescriptors->Pipeline() == pipeline)
            return mDescriptors;

        std::vector<vk::Image> sampled;
        std::vector<vk::Image> stored;
        for (const auto& target : pipeline->layout.slots)
        {
            const auto found = mResources.find(target.binding);
            require(found != mResources.end(),
                    "A shader binding has no resource");
            if (const auto& image = found->second.image)
                (target.type == Type::eStorageImage ? stored : sampled)
                    .push_back(image->image.image);
        }
        for (const auto image : sampled)
            require(!std::ranges::contains(stored, image),
                    "An image cannot be sampled and written by one dispatch");

        mDescriptors = skr::MakeArc<ComputeDescriptors>(pipeline, mResources);
        return mDescriptors;
    }

    ComputeCommand ComputeBindings::command(
        std::function<void(vk::CommandBuffer)> dispatch)
    {
        require(mConstants.size() == mProgram->pipeline->layout.constantsSize,
                "Push constants were not set");

        ComputeCommand result;
        result.dispatch = true;
        result.record =
            [set = descriptors(), constants = mConstants,
             dispatch = std::move(dispatch)](const vk::CommandBuffer cmd) {
                using Layout = vk::ImageLayout;
                set->TransitionImages(cmd, Layout::eShaderReadOnlyOptimal,
                                      Layout::eGeneral);
                set->Bind(cmd, constants);
                dispatch(cmd);
                set->TransitionImages(cmd, Layout::eGeneral,
                                      Layout::eShaderReadOnlyOptimal);
            };
        return result;
    }

    ComputeCommand ComputeBindings::Dispatch(
        const std::uint32_t x, const std::uint32_t y, const std::uint32_t z)
    {
        const auto  host = ComputeHost::Lock(mProgram->host);
        const auto& max  = host->Limits().maxComputeWorkGroupCount;
        require(x <= max[0] && y <= max[1] && z <= max[2],
                "Workgroup count exceeds the device limit");

        return command([x, y, z](const vk::CommandBuffer cmd) {
            cmd.dispatch(x, y, z);
        });
    }

    ComputeCommand ComputeBindings::DispatchThreads(
        const std::uint32_t x, const std::uint32_t y, const std::uint32_t z)
    {
        const auto& local = mProgram->pipeline->localSize;
        const auto  groups =
            [](const std::uint32_t threads, const std::uint32_t size) {
                return threads / size + (threads % size != 0 ? 1u : 0u);
            };
        return Dispatch(groups(x, local[0]), groups(y, local[1]),
                        groups(z, local[2]));
    }

    ComputeCommand ComputeBindings::DispatchIndirect(
        const ComputeRawBuffer& args)
    {
        require(args.SizeBytes() >= sizeof(vk::DispatchIndirectCommand),
                "Indirect arguments need three uint32 values");

        return command(
            [buffer = args.mStorage->buffer](const vk::CommandBuffer cmd) {
                cmd.dispatchIndirect(buffer->Get(), 0);
            });
    }
} // namespace FREYA_NAMESPACE
