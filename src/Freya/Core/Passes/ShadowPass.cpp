#include "Freya/Core/Passes/ShadowPass.hpp"

#include <utility>

namespace FREYA_NAMESPACE
{
    ShadowPass::ShadowPass(const skr::Arc<FreyaOptions>& freyaOptions,
                           skr::Arc<VirtualShadowMap>
                               virtualShadowMap) :
        mFreyaOptions(freyaOptions), mVsm(std::move(virtualShadowMap))
    {
    }

    void ShadowPass::StealResourcesFrom(ShadowPass& other)
    {
        if (this == &other)
            return;
        mVsm = std::move(other.mVsm);
    }

    void ShadowPass::Update(const LightService& lights,
                            const glm::vec3&    cameraPos)
    {
        if (!mVsm)
            return;
        mVsm->SetLights(
            lights, cameraPos,
            HasFlag(mFreyaOptions->renderFlags, RenderFlags::Shadows));
    }

} // namespace FREYA_NAMESPACE
