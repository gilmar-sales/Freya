#include "Freya/Builders/ShadowPassBuilder.hpp"

#include <utility>

namespace FREYA_NAMESPACE
{
    skr::Arc<ShadowPass> ShadowPassBuilder::Build()
    {
        const auto pages =
            mVsmPhysicalPages != 0 ? mVsmPhysicalPages
            : HasFlag(mWindowOptions->renderFlags, RenderFlags::Shadows)
                ? GetVsmSettings(*mWindowOptions).physicalPages
                : 0u;
        auto map = skr::MakeArc<VirtualShadowMap>(
            mDevice, mWindowOptions, mServiceProvider, mBoneResources,
            mMaterials, pages);
        if (!mVsmPhysicalPages && map->PoolPages() != pages)
        {
            if (map->PoolPages())
                mWindowOptions->vsmPhysicalPages = map->PoolPages();
            else
                ApplyShadowQuality(*mWindowOptions, ShadowQuality::Off);
        }
        return skr::MakeArc<ShadowPass>(mWindowOptions, std::move(map));
    }
} // namespace FREYA_NAMESPACE
