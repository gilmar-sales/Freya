#include "../Support/GpuTestUpscaler.hpp"

#include <Freya/Freya.hpp>

#include <gtest/gtest.h>

#include <cstdint>
#include <exception>
#include <string>
#include <vector>

namespace
{
    struct BakeCheck
    {
        bool                    ran           = false;
        bool                    baked         = false;
        bool                    staleRejected = false;
        bool                    sizeRejected  = false;
        fra::ImpostorBakeResult result;
        std::string             error;
    };

    BakeCheck gCheck;

    /// Unit cube centred on the origin, counter-clockwise from outside.
    void Cube(std::vector<fra::Vertex>&   vertices,
              std::vector<std::uint32_t>& indices)
    {
        const fra::Vec3 normals[] = {
            { 1, 0, 0 },  { -1, 0, 0 }, { 0, 1, 0 },
            { 0, -1, 0 }, { 0, 0, 1 },  { 0, 0, -1 }
        };
        for (const auto& n : normals)
        {
            const fra::Vec3 up =
                n.y != 0.0f ? fra::Vec3 { 0, 0, 1 } : fra::Vec3 { 0, 1, 0 };
            const fra::Vec3 right = fra::Cross(up, n);
            const auto      base  = static_cast<std::uint32_t>(vertices.size());
            for (const auto& c : { fra::Vec2 { -1, -1 }, fra::Vec2 { 1, -1 },
                                   fra::Vec2 { 1, 1 }, fra::Vec2 { -1, 1 } })
            {
                fra::Vertex v {};
                v.position = (n + right * c.x + up * c.y) * 0.5f;
                v.color    = { 1, 1, 1 };
                v.normal   = n;
                v.tangent  = right;
                vertices.push_back(v);
            }
            for (const std::uint32_t i : { 0u, 1u, 2u, 0u, 2u, 3u })
                indices.push_back(base + i);
        }
    }

    class ImpostorBakeApp final : public fra::AbstractApplication
    {
      public:
        explicit ImpostorBakeApp(
            const skr::Arc<skr::ServiceProvider>& serviceProvider) :
            AbstractApplication(serviceProvider)
        {
        }

        void StartUp() override
        {
            try
            {
                const auto services = GetRootServiceProvider();
                auto       meshes   = services->GetService<fra::MeshPool>();
                auto materials = services->GetService<fra::MaterialBuilder>();

                std::vector<fra::Vertex>   vertices;
                std::vector<std::uint32_t> indices;
                Cube(vertices, indices);

                const fra::ImpostorBakePart part {
                    .mesh     = meshes->CreateMesh(vertices, indices),
                    .material = materials->Build(),
                };

                fra::ImpostorBaker baker(GetMainServiceProvider());
                const auto         result = baker.Bake(
                    std::span(&part, 1),
                    { .gridSize = 5, .frameSize = 32, .keepPixels = true });
                gCheck.baked = result.has_value();
                if (result)
                    gCheck.result = *result;

                gCheck.sizeRejected =
                    !baker.Bake(std::span(&part, 1), { .frameSize = 48 });
                const fra::ImpostorBakePart stale {};
                gCheck.staleRejected = !baker.Bake(std::span(&stale, 1));
                gCheck.ran           = true;
            }
            catch (const std::exception& e)
            {
                gCheck.error = e.what();
            }
        }

        void Update() override
        {
            if (mWindow)
                mWindow->Close();
        }
    };

    const std::uint8_t* Texel(const std::vector<std::uint8_t>& map,
                              const std::uint32_t x, const std::uint32_t y)
    {
        return &map[(y * 160u + x) * 4u];
    }
} // namespace

TEST(ImpostorBake, BakesACubeFromEveryHemisphereFrame)
{
    const auto app =
        skr::ApplicationBuilder()
            .WithExtension<fra::FreyaExtension>([](fra::FreyaExtension freya) {
                freya.WithOptions([](fra::EngineOptionsBuilder& o) {
                    o.SetShaderRoot(FREYA_SHADER_ROOT);
                    FreyaGpuTests::ApplyTestUpscaler(o);
                    o.SetTitle("ImpostorBake")
                        .SetWidth(64)
                        .SetHeight(64)
                        .SetVSync(false)
                        .SetFullscreen(false);
                });
            })
            .Build<ImpostorBakeApp>();
    app->Run();

    ASSERT_TRUE(gCheck.ran) << gCheck.error;
    ASSERT_TRUE(gCheck.baked);
    EXPECT_TRUE(gCheck.sizeRejected);
    EXPECT_TRUE(gCheck.staleRejected);

    const auto& atlas  = gCheck.result.atlas;
    const auto& pixels = gCheck.result.pixels;
    EXPECT_TRUE(atlas.albedo);
    EXPECT_EQ(atlas.mipLevels, 4u);
    EXPECT_NEAR(atlas.radius, 0.866f, 1e-3f);
    ASSERT_EQ(pixels.albedo.size(), 4u);

    // Every frame sees the cube in its middle and nothing in its corner.
    for (std::uint32_t row = 0; row < 5; ++row)
    {
        for (std::uint32_t column = 0; column < 5; ++column)
        {
            const auto x = column * 32 + 16;
            const auto y = row * 32 + 16;
            EXPECT_EQ(Texel(pixels.albedo[0], x, y)[3], 255)
                << column << ',' << row;
            EXPECT_EQ(Texel(pixels.albedo[0], column * 32, row * 32)[3], 0)
                << column << ',' << row;
        }
    }

    // The centre frame looks down -Y at the top face.
    const auto* top = Texel(pixels.normalDepth[0], 80, 80);
    EXPECT_NEAR(top[0], 128, 2);
    EXPECT_NEAR(top[1], 255, 2);
    EXPECT_NEAR(top[2], 128, 2);
    // Face at 0.5 from the centre: depth (radius - 0.5) / (2 * radius).
    EXPECT_NEAR(top[3], 54, 2);
    // Default material: white albedo.
    EXPECT_NEAR(Texel(pixels.albedo[0], 80, 80)[0], 255, 2);
}
