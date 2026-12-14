#pragma once

#include "Freya/Core/Lighting/VolumetricMath.hpp"
#include "Freya/Core/Vulkan/CommandPool.hpp"
#include "Freya/Core/Vulkan/Device.hpp"
#include "Freya/Core/Vulkan/Image.hpp"

#include <cstdint>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    /// Vulkan handles owned by a VolumetricPass, handed over by the builder.
    struct VolumetricResources
    {
        vk::Pipeline                   pipeline {};
        vk::PipelineLayout             pipelineLayout {};
        vk::DescriptorSetLayout        volumeSetLayout {};
        vk::DescriptorPool             descriptorPool {};
        std::vector<vk::DescriptorSet> volumeSets; ///< one per frame in flight
        vk::Sampler                    sampler {};
    };

    /// Medium and slice settings for one frame, read from LightService.
    struct VolumetricParams
    {
        bool      enabled         = false;
        float     farZ            = 120.0f;
        float     density         = 0.03f;
        float     heightFalloff   = 0.1f;
        float     baseHeight      = 0.0f;
        float     anisotropy      = 0.6f;
        float     sunStrength     = 1.0f;
        float     ambientStrength = 0.15f;
        glm::vec3 ambientColor    = glm::vec3(0.62f, 0.70f, 0.80f);
    };

    /**
     * @brief Froxel volumetric fog: one compute pass per frame that writes a
     * 3D volume of accumulated in-scatter (rgb) and transmittance (a), read by
     * the lighting pass.
     *
     * Each frame in flight owns its volume, so the GPU never writes the volume
     * the previous frame's lighting still reads. The grid is
     * ceil(extent / kVolumetricTilePixels) columns by kVolumetricSlices
     * slices. When the feature is off the volumes are 1 x 1 x 1 and the pass
     * only sets their initial layout.
     */
    class VolumetricPass
    {
      public:
        VolumetricPass(const skr::Arc<Device>& device,
                       VolumetricResources     resources,
                       std::uint32_t           frameCount);

        ~VolumetricPass();

        VolumetricPass(const VolumetricPass&)            = delete;
        VolumetricPass& operator=(const VolumetricPass&) = delete;

        /// Re-creates the per-frame volumes when the render extent or the
        /// enabled state changes. Cheap otherwise.
        void Resize(vk::Extent2D renderExtent, bool enabled);

        /**
         * @brief Records the volume update for one frame.
         *
         * @param lightingSet The deferred lighting set of this frame (set 0):
         *        camera, lights and virtual shadow maps.
         */
        void Execute(const skr::Arc<CommandPool>& commandPool,
                     std::uint32_t                frameIndex,
                     vk::DescriptorSet            lightingSet,
                     const VolumetricParams&      params);

        /// The frame's volume, sampled by the lighting pass (binding 28).
        [[nodiscard]] vk::ImageView GetOutputView(
            std::uint32_t frameIndex) const;
        /// The frame's volume image (GENERAL layout while the frame runs);
        /// null when the index is out of range. Used by GPU tests to read
        /// the froxels back.
        [[nodiscard]] skr::Arc<Image> GetOutputImage(
            std::uint32_t frameIndex) const;
        [[nodiscard]] vk::Sampler GetSampler() const { return mSampler; }

        /// Grid of the current volumes: x columns, y rows, z slices.
        [[nodiscard]] glm::uvec3 GetGridSize() const { return mSize; }

      private:
        void createVolumes(glm::uvec3 size);
        void destroyVolumes();

        skr::Arc<Device>             mDevice;
        VolumetricResources          mResources;
        std::uint32_t                mFrameCount = 0;
        vk::Sampler                  mSampler {};
        glm::uvec3                   mSize {};
        std::vector<skr::Arc<Image>> mVolumes;
        /// False until the frame's volume has been moved to GENERAL.
        std::vector<bool> mInitialized;
    };
} // namespace FREYA_NAMESPACE
