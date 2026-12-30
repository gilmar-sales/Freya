#include <Freya/Asset/TextureFormat.hpp>

#include <gtest/gtest.h>

TEST(TextureFormat, BlockCompressionFlag)
{
    static_assert(!fra::IsBlockCompressed(fra::TextureFormat::Rgba8Unorm));
    static_assert(!fra::IsBlockCompressed(fra::TextureFormat::R8Unorm));
    static_assert(fra::IsBlockCompressed(fra::TextureFormat::Bc5Unorm));
    static_assert(fra::IsBlockCompressed(fra::TextureFormat::Bc7Unorm));
    SUCCEED();
}

TEST(TextureFormat, UncompressedMipSizeIsTexelCount)
{
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Rgba8Unorm, 4, 4), 64u);
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::R8Unorm, 4, 4), 16u);
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::R8Unorm, 1, 1), 1u);
}

TEST(TextureFormat, BlockCompressedMipSizePadsToWholeBlocks)
{
    // 16 bytes per 4x4 block.
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Bc7Unorm, 8, 8), 64u);
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Bc7Unorm, 4, 4), 16u);
    // A 1x1 or 3x3 level still takes one block.
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Bc5Unorm, 1, 1), 16u);
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Bc5Unorm, 3, 3), 16u);
    // 5x5 needs 2x2 blocks.
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Bc5Unorm, 5, 5), 64u);
}

TEST(TextureFormat, FullMipChainLengthFollowsLargestSide)
{
    EXPECT_EQ(fra::FullMipChainLength(1, 1), 1u);
    EXPECT_EQ(fra::FullMipChainLength(4, 4), 3u);
    EXPECT_EQ(fra::FullMipChainLength(8, 2), 4u);
    EXPECT_EQ(fra::FullMipChainLength(1024, 1024), 11u);
}

TEST(TextureFormat, SrgbFormatsSizeLikeTheirLinearOnes)
{
    static_assert(fra::IsSrgb(fra::TextureFormat::Rgba8Srgb));
    static_assert(fra::IsSrgb(fra::TextureFormat::Bc7Srgb));
    static_assert(!fra::IsSrgb(fra::TextureFormat::Bc7Unorm));
    static_assert(fra::IsBlockCompressed(fra::TextureFormat::Bc7Srgb));
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Rgba8Srgb, 4, 4), 64u);
    EXPECT_EQ(fra::MipByteSize(fra::TextureFormat::Bc7Srgb, 1, 1), 16u);
}
