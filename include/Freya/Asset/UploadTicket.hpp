#pragma once

#include "Freya/Export.hpp"

#include "Freya/Config.hpp"

#include <Skirnir/Skirnir.hpp>

namespace FREYA_NAMESPACE
{
    namespace detail
    {
        struct UploadTicketState;
    }

    /// Progress of an asynchronous upload.
    enum class UploadStatus : std::uint8_t
    {
        Pending, ///< Submitted; the GPU has not finished it yet
        Ready,   ///< The GPU finished the upload; the data is usable
        Failed,  ///< Rejected before submission, or the device was lost
    };

    /**
     * @brief Handle to one asynchronous upload.
     *
     * A default-constructed ticket is Failed (no upload was started). The
     * source data is copied before the call returns, so the caller may free
     * its buffer as soon as the call returns; only the GPU copy is pending.
     *
     * Tickets are cheap to copy and may be read from any thread.
     */
    class FRA_API UploadTicket
    {
      public:
        UploadTicket();
        ~UploadTicket();
        UploadTicket(const UploadTicket& other);
        UploadTicket(UploadTicket&& other);
        UploadTicket& operator=(const UploadTicket& other);
        UploadTicket& operator=(UploadTicket&& other);

        /// Non-blocking poll of the GPU completion state.
        [[nodiscard]] UploadStatus Status() const;

        /// Blocks until the upload is no longer Pending. Returns immediately
        /// for Ready and Failed tickets.
        void Wait() const;

      private:
        friend class TexturePool;

        explicit UploadTicket(skr::Arc<detail::UploadTicketState> state);

        skr::Arc<detail::UploadTicketState> mState;
    };

} // namespace FREYA_NAMESPACE
