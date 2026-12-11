#include "Freya/Asset/MaterialBuilder.hpp"

namespace FREYA_NAMESPACE
{
    MaterialBuilder::MaterialBuilder(skr::Arc<MaterialPool> pool) :
        mPool(std::move(pool))
    {
    }

    MaterialBuilder MaterialBuilder::Edit(skr::Arc<MaterialPool> pool,
                                          const MaterialHandle   material)
    {
        MaterialBuilder builder(std::move(pool));
        if (builder.mPool->Read(material, builder))
            builder.mTarget = material;
        return builder;
    }

    MaterialHandle MaterialBuilder::Build()
    {
        const MaterialHandle handle = mPool->Create(*this);
        if (!mDebugName.empty())
            mPool->SetDebugName(handle, mDebugName);
        return handle;
    }

    bool MaterialBuilder::Apply()
    {
        if (!mTarget || !mPool->Update(*mTarget, *this))
            return false;
        if (!mDebugName.empty())
            mPool->SetDebugName(*mTarget, mDebugName);
        return true;
    }

} // namespace FREYA_NAMESPACE
