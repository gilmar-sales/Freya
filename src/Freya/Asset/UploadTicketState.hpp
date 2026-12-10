#pragma once

#include "Freya/Asset/UploadTicket.hpp"
#include "Freya/Core/Vulkan/Device.hpp"

#include <vulkan/vulkan.hpp>

namespace FREYA_NAMESPACE
{
    namespace detail
    {
        /**
         * @brief Shared state behind an UploadTicket (internal).
         *
         * Owns the fence of one transfer submit. The fence is destroyed with
         * the last reference, so waiters and the pool's completion sweep never
         * race on a destroyed fence.
         */
        struct UploadTicketState
        {
            skr::Arc<Device> device;
            vk::Fence        fence {}; ///< Null when rejected before submit

            ~UploadTicketState()
            {
                if (device && fence)
                    device->Get().destroyFence(fence);
            }
        };
    } // namespace detail
} // namespace FREYA_NAMESPACE
