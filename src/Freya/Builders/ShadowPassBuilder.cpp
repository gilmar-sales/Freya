#include "Freya/Builders/ShadowPassBuilder.hpp"

namespace FREYA_NAMESPACE
{
    skr::Arc<ShadowPass> ShadowPassBuilder::Build()
    {
        const auto pages =
            mVsmPhysicalPages != 0 ? mVsmPhysicalPages
                                   : mWindowOptions->vsmPhysicalPages;
        return skr::MakeArc<ShadowPass>(
            mWindowOptions,
            skr::MakeArc<VirtualShadowMap>(
                mDevice, mWindowOptions, mServiceProvider, mBoneResources,
                mMaterials, pages));
    }
} // namespace FREYA_NAMESPACE
