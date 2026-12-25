#include <Freya/Terrain/TerrainData.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <numeric>

namespace
{
    fra::TerrainDesc Small()
    {
        return { .resolution = 33,
                 .chunkSize  = 16,
                 .width      = 32,
                 .depth      = 32,
                 .minHeight  = -16,
                 .maxHeight  = 48 };
    }

    fra::TerrainBrush Brush(float x, float z, float radius)
    {
        return { .center = { x, z }, .radius = radius };
    }

    int Sum(const fra::TerrainWeights& w)
    {
        return std::accumulate(w.begin(), w.end(), 0);
    }
} // namespace

TEST(TerrainData, RejectsInvalidDescriptions)
{
    auto desc      = Small();
    desc.chunkSize = 10; // 32 is not a multiple
    EXPECT_FALSE(fra::TerrainData::IsValid(desc));
    EXPECT_THROW(fra::TerrainData { desc }, std::invalid_argument);
}

TEST(TerrainData, RaiseIsCentredAndReportsChangedSamples)
{
    fra::TerrainData data(Small());
    const auto       rect = data.Raise(Brush(0, 0, 4), 2.0f);
    EXPECT_FLOAT_EQ(data.SampleHeight({ 0, 0 }), 2.0f);
    EXPECT_FLOAT_EQ(data.SampleHeight({ 8, 8 }), 0.0f);
    EXPECT_GE(rect.x0, 12u);
    EXPECT_LE(rect.x1, 20u);
    EXPECT_TRUE(data.Raise(Brush(100, 100, 4), 2.0f).Empty());
}

TEST(TerrainData, OnlyTouchedChunksChangeRevision)
{
    fra::TerrainData data(Small());
    const auto       far  = data.GeometryRevision(1, 1);
    const auto       near = data.GeometryRevision(0, 0);
    data.Raise(Brush(-10, -10, 2), 1.0f);
    EXPECT_NE(data.GeometryRevision(0, 0), near);
    EXPECT_EQ(data.GeometryRevision(1, 1), far);

    const auto painted = data.GeometryRevision(0, 0);
    data.Paint(Brush(-10, -10, 2), 1, 1.0f);
    EXPECT_EQ(data.GeometryRevision(0, 0), painted);
}

TEST(TerrainData, PaintKeepsWeightsNormalised)
{
    fra::TerrainData data(Small());
    data.Paint(Brush(0, 0, 8), 1, 0.4f);
    data.Paint(Brush(0, 0, 8), 2, 0.7f);
    const auto weights = data.Weights(16, 16);
    EXPECT_EQ(Sum(weights), 255);
    EXPECT_GT(weights[2], weights[1]);
    data.Paint(Brush(0, 0, 8), 3, 1.0f);
    EXPECT_EQ(data.Weights(16, 16)[3], 255);
}

TEST(TerrainData, RaycastHitsSculptedSurfaceAndSkipsHoles)
{
    fra::TerrainData data(Small());
    data.Flatten(Brush(0, 0, 100), 5.0f, 100.0f);
    const fra::Ray ray { { 0.3f, 20.0f, 0.3f }, { 0, -1, 0 } };
    const auto     hit = data.Raycast(ray);
    ASSERT_TRUE(hit.has_value());
    EXPECT_NEAR(*hit, 15.0f, 0.01f);

    data.SetHoles(Brush(0, 0, 3), true);
    EXPECT_TRUE(data.IsHole({ 0.3f, 0.3f }));
    EXPECT_FALSE(data.Raycast(ray).has_value());
}

TEST(TerrainData, ObliqueRaycastMatchesSampledHeight)
{
    fra::TerrainData data(Small());
    data.Raise(Brush(2, 3, 10), 9.0f);
    const fra::Ray ray { { -30.0f, 25.0f, -20.0f },
                         fra::Normalize(fra::Vec3(30, -22, 22)) };
    const auto     hit = data.Raycast(ray);
    ASSERT_TRUE(hit.has_value());
    const auto p = ray.At(*hit);
    EXPECT_NEAR(p.y, data.SampleHeight({ p.x, p.z }), 0.01f);
}

TEST(TerrainData, CaptureAndApplyUndoAnEdit)
{
    fra::TerrainData data(Small());
    const auto       before = data;
    auto             rect   = data.Raise(Brush(0, 0, 5), 3.0f);
    rect.Add(data.Paint(Brush(2, 0, 3), 2, 1.0f));
    rect.Add(data.SetHoles(Brush(-3, 0, 2), true));

    const auto redo = data.Capture(rect);
    data.Apply(before.Capture(rect));
    EXPECT_TRUE(std::ranges::equal(data.Heights(), before.Heights()));
    EXPECT_TRUE(std::ranges::equal(data.AllWeights(), before.AllWeights()));
    EXPECT_FALSE(data.IsHole({ -3, 0 }));

    data.Apply(redo);
    EXPECT_FLOAT_EQ(data.SampleHeight({ 0, 0 }), 3.0f);
    EXPECT_TRUE(data.IsHole({ -3, 0 }));
}

TEST(TerrainData, SerializeRoundTripsAndRejectsTruncation)
{
    fra::TerrainData data(Small());
    data.Generate(
        { .noise = { .seed = 7, .frequency = 0.1f }, .amplitude = 10 });
    data.Paint(Brush(0, 0, 8), 5, 1.0f);
    data.SetHoles(Brush(4, 4, 2), true);

    auto       bytes  = data.Serialize();
    const auto loaded = fra::TerrainData::Deserialize(bytes);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(loaded->Desc(), data.Desc());
    for (std::size_t i = 0; i < data.Heights().size(); ++i)
        ASSERT_NEAR(loaded->Heights()[i], data.Heights()[i], 0.001f);
    EXPECT_TRUE(std::ranges::equal(loaded->AllWeights(), data.AllWeights()));
    EXPECT_TRUE(loaded->IsHole({ 4, 4 }));
    // Quantised values are stable across saves.
    EXPECT_EQ(loaded->Serialize(), bytes);

    bytes.pop_back();
    EXPECT_FALSE(fra::TerrainData::Deserialize(bytes).has_value());
}

TEST(TerrainData, ResampleAndRaw16KeepTheLandscape)
{
    fra::TerrainData data(Small(), 4.0f);
    data.Raise(Brush(0, 0, 10), 8.0f);
    auto desc        = Small();
    desc.resolution  = 65;
    const auto finer = data.Resample(desc);
    EXPECT_NEAR(finer.SampleHeight({ 0, 0 }), 12.0f, 0.01f);

    fra::TerrainData other(Small());
    ASSERT_TRUE(other.ImportRaw16(data.ExportRaw16()));
    EXPECT_NEAR(other.SampleHeight({ 0, 0 }), 12.0f, 0.01f);
    EXPECT_FALSE(other.ImportRaw16(std::vector<std::byte>(10)));
}

TEST(TerrainData, ChunkMeshKeepsItsIndexCountsWithHoles)
{
    fra::TerrainData data(Small());
    const auto       solid = data.BuildChunkMesh(0, 0);
    data.SetHoles(Brush(-8, -8, 6), true);
    const auto holed = data.BuildChunkMesh(0, 0);

    ASSERT_EQ(solid.lods.size(), 4u);
    EXPECT_EQ(solid.vertices.size(), 17u * 17u + 4u * 16u);
    ASSERT_EQ(holed.lods.size(), solid.lods.size());
    for (std::size_t i = 0; i < solid.lods.size(); ++i)
    {
        EXPECT_EQ(holed.lods[i].size(), solid.lods[i].size());
        EXPECT_LT(*std::ranges::max_element(holed.lods[i]),
                  holed.vertices.size());
    }
    EXPECT_NE(holed.lods[0], solid.lods[0]);
}

TEST(TerrainData, ErosionAndSculptToolsChangeTheSurfaceWithinLimits)
{
    fra::TerrainData data(Small());
    data.Raise(Brush(0, 0, 6), 20.0f);
    const float peak = data.SampleHeight({ 0, 0 });
    data.ThermalErosion(Brush(0, 0, 14), 30.0f, 20);
    EXPECT_LT(data.SampleHeight({ 0, 0 }), peak);
    EXPECT_FALSE(data.HydraulicErosion(Brush(0, 0, 14), {}).Empty());
    EXPECT_FALSE(data.Smooth(Brush(0, 0, 14), 1.0f).Empty());
    EXPECT_FALSE(data.Noise(Brush(0, 0, 14), {}, 2.0f).Empty());
    EXPECT_FALSE(data.Terrace(Brush(0, 0, 14), 3.0f, 1.0f).Empty());
    EXPECT_FALSE(data.Ramp({ -10, 0, 0 }, { 10, 8, 0 }, 3, 0.5f).Empty());
    EXPECT_NEAR(data.SampleHeight({ 0, 0 }), 4.0f, 0.5f);
    const std::vector<float> image(16, 1.0f);
    EXPECT_FALSE(data.Stamp(Brush(0, 0, 4), image, 4, 4, 2.0f).Empty());
    for (const float h : data.Heights())
    {
        ASSERT_GE(h, -16.0f);
        ASSERT_LE(h, 48.0f);
    }
}

TEST(TerrainData, AutoPaintFollowsHeightAndSlope)
{
    fra::TerrainData data(Small());
    data.Ramp({ -16, 0, 0 }, { 16, 30, 0 }, 40, 1.0f);
    const fra::TerrainPaintRule rules[] = {
        { .layer = 1, .minHeight = 20, .blend = 1 }
    };
    data.AutoPaint(rules);
    EXPECT_EQ(data.Weights(1, 16)[0], 255);
    EXPECT_EQ(data.Weights(31, 16)[1], 255);
}
