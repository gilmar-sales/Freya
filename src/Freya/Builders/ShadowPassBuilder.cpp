#include "Freya/Builders/ShadowPassBuilder.hpp"

namespace FREYA_NAMESPACE
{
    skr::Arc<ShadowPass> ShadowPassBuilder::Build()
    {
        const auto pages = mVsmPhysicalPages != 0
                               ? mVsmPhysicalPages
                               : mFreyaOptions->vsmPhysicalPages;
        return skr::MakeArc<ShadowPass>(
            mFreyaOptions,
            skr::MakeArc<VirtualShadowMap>(mDevice, mFreyaOptions,
                                           mServiceProvider, mBoneResources,
                                           mMaterials, pages));
    }
} // namespace FREYA_NAMESPACE
