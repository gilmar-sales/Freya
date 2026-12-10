#include "Freya/Asset/UploadTicket.hpp"

#include "Freya/Asset/UploadTicketState.hpp"

namespace FREYA_NAMESPACE
{
    UploadTicket::UploadTicket() = default;

    UploadTicket::~UploadTicket() = default;

    UploadTicket::UploadTicket(const UploadTicket& other) = default;

    UploadTicket::UploadTicket(UploadTicket&& other) = default;

    UploadTicket& UploadTicket::operator=(const UploadTicket& other) = default;

    UploadTicket& UploadTicket::operator=(UploadTicket&& other) = default;

    UploadTicket::UploadTicket(skr::Arc<detail::UploadTicketState> state) :
        mState(std::move(state))
    {
    }

    UploadStatus UploadTicket::Status() const
    {
        if (!mState || !mState->fence)
            return UploadStatus::Failed;

        const auto result = mState->device->Get().getFenceStatus(mState->fence);
        if (result == vk::Result::eSuccess)
            return UploadStatus::Ready;
        if (result == vk::Result::eNotReady)
            return UploadStatus::Pending;
        return UploadStatus::Failed; // e.g. VK_ERROR_DEVICE_LOST
    }

    void UploadTicket::Wait() const
    {
        if (!mState || !mState->fence)
            return;

        // Result is reflected by Status(): a lost device reads as Failed.
        (void) mState->device->Get().waitForFences(
            1, &mState->fence, VK_TRUE, UINT64_MAX);
    }
} // namespace FREYA_NAMESPACE
