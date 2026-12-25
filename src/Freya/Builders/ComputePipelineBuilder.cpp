#include "Freya/Builders/ComputePipelineBuilder.hpp"

#include <spirv_reflect.h>

#include <algorithm>
#include <stdexcept>

namespace FREYA_NAMESPACE
{
    namespace
    {
        void require(const bool valid, const char* message)
        {
            if (!valid)
                throw std::invalid_argument(message);
        }

        vk::Format StorageFormat(const SpvImageFormat format)
        {
            switch (format)
            {
                case SpvImageFormatR32f:
                    return vk::Format::eR32Sfloat;
                case SpvImageFormatRgba16f:
                    return vk::Format::eR16G16B16A16Sfloat;
                case SpvImageFormatRgba32f:
                    return vk::Format::eR32G32B32A32Sfloat;
                case SpvImageFormatRgba8:
                    return vk::Format::eR8G8B8A8Unorm;
                default:
                    throw std::invalid_argument(
                        "Storage images must declare r32f, rgba16f, rgba32f "
                        "or rgba8");
            }
        }

        ComputeSlot ReflectSlot(const SpvReflectDescriptorBinding& binding)
        {
            require(binding.set == 0, "Compute shaders may only use set 0");
            require(binding.count == 1, "Descriptor arrays are not supported");

            ComputeSlot slot;
            slot.binding = binding.binding;
            slot.type =
                static_cast<vk::DescriptorType>(binding.descriptor_type);

            using Type = vk::DescriptorType;
            if (slot.type == Type::eStorageBuffer ||
                slot.type == Type::eUniformBuffer)
                return slot;

            require(slot.type == Type::eStorageImage ||
                        slot.type == Type::eCombinedImageSampler,
                    "Unsupported compute descriptor type");
            require((binding.image.dim == SpvDim2D ||
                     binding.image.dim == SpvDim3D) &&
                        !binding.image.arrayed && !binding.image.ms,
                    "Compute images must be plain 2D or 3D");

            slot.volume = binding.image.dim == SpvDim3D;
            if (slot.type == Type::eStorageImage)
                slot.imageFormat = StorageFormat(binding.image.image_format);
            return slot;
        }

        /// End of the last member: the reflected block size is padded to 16.
        std::uint32_t ConstantsSize(const SpvReflectShaderModule& module)
        {
            require(module.push_constant_block_count <= 1,
                    "Only one push constant block is supported");
            if (module.push_constant_block_count == 0)
                return 0;

            const auto&   block = module.push_constant_blocks[0];
            std::uint32_t end   = 0;
            for (std::uint32_t i = 0; i < block.member_count; ++i)
            {
                const auto& member = block.members[i];
                end = std::max(end, member.offset + member.size);
            }
            return (end + 3u) & ~3u;
        }
    } // namespace

    skr::Arc<ComputePipeline> ComputePipelineBuilder::Build(
        const std::string& name, std::vector<std::uint32_t> code) const
    {
        auto result    = skr::MakeArc<ComputePipeline>();
        result->device = mDevice;
        result->code   = std::move(code);
        reflect(*result);
        createLayouts(*result);

        const auto device = mDevice->Get();
        const auto module =
            device.createShaderModuleUnique({ {}, result->code });
        const vk::PipelineShaderStageCreateInfo stage(
            {}, vk::ShaderStageFlagBits::eCompute, *module, "main");

        auto created = device.createComputePipelineUnique(
            mDevice->GetPipelineCache(),
            { {}, stage, *result->pipelineLayout });
        if (created.result != vk::Result::eSuccess)
            throw std::runtime_error("Cannot create compute pipeline " + name);
        result->pipeline = std::move(created.value);

        mDevice->SetObjectName(*result->pipeline, name);
        return result;
    }

    void ComputePipelineBuilder::reflect(ComputePipeline& pipeline) const
    {
        const spv_reflect::ShaderModule reflection(pipeline.code);
        require(reflection.GetResult() == SPV_REFLECT_RESULT_SUCCESS,
                "Invalid SPIR-V");

        const auto& module = reflection.GetShaderModule();
        require(module.entry_point_count == 1 &&
                    module.shader_stage == SPV_REFLECT_SHADER_STAGE_COMPUTE_BIT,
                "Expected a compute shader with a single entry point");

        const auto& local  = module.entry_points[0].local_size;
        pipeline.localSize = { local.x, local.y, local.z };

        auto& layout = pipeline.layout;
        for (std::uint32_t i = 0; i < module.descriptor_binding_count; ++i)
            layout.slots.push_back(ReflectSlot(module.descriptor_bindings[i]));
        std::ranges::sort(layout.slots, {}, &ComputeSlot::binding);

        layout.constantsSize = ConstantsSize(module);
        require(layout.constantsSize <= mLimits.maxPushConstantsSize,
                "Push constants exceed the device limit");
    }

    void ComputePipelineBuilder::createLayouts(ComputePipeline& pipeline) const
    {
        constexpr auto compute = vk::ShaderStageFlagBits::eCompute;

        std::vector<vk::DescriptorSetLayoutBinding> bindings;
        for (const auto& slot : pipeline.layout.slots)
            bindings.emplace_back(slot.binding, slot.type, 1, compute);

        const auto device = mDevice->Get();
        pipeline.setLayout =
            device.createDescriptorSetLayoutUnique({ {}, bindings });

        const vk::PushConstantRange range(compute, 0,
                                          pipeline.layout.constantsSize);
        vk::PipelineLayoutCreateInfo info;
        info.setSetLayouts(*pipeline.setLayout);
        if (range.size > 0)
            info.setPushConstantRanges(range);
        pipeline.pipelineLayout = device.createPipelineLayoutUnique(info);
    }
} // namespace FREYA_NAMESPACE
