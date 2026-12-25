#pragma once

#include "Freya/Export.hpp"
#include "Freya/Scene/AssetHandle.hpp"

#include <Skirnir/Common/Arc.hpp>

namespace FREYA_NAMESPACE
{
    /// Storage image that can also be sampled by another dispatch.
    class FRA_API ComputeImage
    {
      public:
        struct Storage;
        explicit ComputeImage(skr::Arc<Storage> storage);

        /// Borrowed material texture. Keep this 2D image alive while in use.
        [[nodiscard]] TextureHandle AsTexture();

      private:
        friend class ComputeBindings;
        skr::Arc<Storage> mStorage;
    };
} // namespace FREYA_NAMESPACE
