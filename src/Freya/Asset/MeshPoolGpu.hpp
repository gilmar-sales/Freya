#pragma once

/**
 * @file MeshPoolGpu.hpp
 * @brief Internal GPU mesh-table sync (IndirectDrawSystem). Not public API.
 */

#include "Freya/Asset/GpuScene.hpp"
#include "Freya/Asset/MeshPool.hpp"
#include "Freya/Core/Gpu/ImpostorGpu.hpp"

#include <cstdint>
#include <vector>

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    class MeshPoolGpuAccess
    {
      public:
        /// Changes whenever a mesh is created or destroyed.
        [[nodiscard]] static std::uint64_t Revision(const MeshPool& pool);
        static void FillMeshInfos(const MeshPool&        pool,
                                  std::vector<MeshInfo>& out);
        /// Binds the shared vertex (binding 0) and uint32 index buffers.
        static void BindGeometry(const MeshPool&   pool,
                                 vk::CommandBuffer commandBuffer);
        static void FillImpostors(const MeshPool&            pool,
                                  std::vector<ImpostorInfo>& out);
        static void FillMeshLods(const MeshPool&           pool,
                                 std::vector<MeshLodInfo>& out);
    };

} // namespace FREYA_NAMESPACE
