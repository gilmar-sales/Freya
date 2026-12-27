#pragma once

#include "Freya/Config.hpp"

#include <compare>
#include <cstdint>
#include <functional>

namespace FREYA_NAMESPACE
{
    struct MeshTag
    {
    };
    struct MaterialTag
    {
    };
    struct TextureTag
    {
    };
    struct StaticInstancesTag
    {
    };

    /**
     * @brief Typed asset handle: pool slot index plus generation.
     *
     * A default-constructed handle is null (generation 0). A handle becomes
     * stale when its asset is destroyed: the slot's generation advances, so
     * pool lookups with the old handle fail even if the index was reused.
     * Index() is the pool slot and the GPU-side index; it is reused, so never
     * store it as a persistent key. Compare and store whole handles.
     *
     * Layout: 32-bit index + 32-bit generation (8 bytes).
     */
    template <typename Tag>
    class AssetHandle
    {
      public:
        constexpr AssetHandle() = default;

        /// Constructed only by pools; generation 0 is reserved for null.
        constexpr AssetHandle(std::uint32_t index, std::uint32_t generation) :
            mIndex(index), mGeneration(generation)
        {
        }

        [[nodiscard]] constexpr std::uint32_t Index() const { return mIndex; }

        [[nodiscard]] constexpr std::uint32_t Generation() const
        {
            return mGeneration;
        }

        [[nodiscard]] constexpr bool IsValid() const
        {
            return mGeneration != 0;
        }

        constexpr explicit operator bool() const { return IsValid(); }

        constexpr auto operator<=>(const AssetHandle& other) const
        {
            if (auto c = mGeneration <=> other.mGeneration; c != 0)
                return c;
            return mIndex <=> other.mIndex;
        }

        constexpr bool operator==(const AssetHandle& other) const
        {
            return mIndex == other.mIndex && mGeneration == other.mGeneration;
        }

      private:
        std::uint32_t mIndex      = 0;
        std::uint32_t mGeneration = 0;
    };

    using MeshHandle            = AssetHandle<MeshTag>;
    using MaterialHandle        = AssetHandle<MaterialTag>;
    using TextureHandle         = AssetHandle<TextureTag>;
    using StaticInstancesHandle = AssetHandle<StaticInstancesTag>;

} // namespace FREYA_NAMESPACE

template <typename Tag>
struct std::hash<FREYA_NAMESPACE::AssetHandle<Tag>>
{
    std::size_t operator()(
        const FREYA_NAMESPACE::AssetHandle<Tag>& h) const noexcept
    {
        if (!h.IsValid())
            return 0;
        const auto packed =
            (static_cast<std::uint64_t>(h.Generation()) << 32) | h.Index();
        return std::hash<std::uint64_t> {}(packed);
    }
};
