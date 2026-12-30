#include "Freya/Math/Math.hpp"
#include <Freya/Freya.hpp>

#include <FreyaExamples/DebugOverlay.hpp>
#include <FreyaExamples/ExampleLogging.hpp>
#include <FreyaExamples/FlyCam.hpp>
#include <FreyaExamples/GroundMesh.hpp>

#include <assimp/Importer.hpp>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    constexpr float kPi  = 3.14159265358979f;
    constexpr float kFov = 60.0f;

    enum class Shape
    {
        Ship,
        TorusKnot,
        Rock,
        SplitRock
    };

    struct Geometry
    {
        std::vector<fra::Vertex>   vertices;
        std::vector<std::uint32_t> indices;
    };

    /// Every mesh of a model file merged into one. MeshPool does not hand
    /// back imported vertices, which forcing a LOD and the wireframe need.
    /// The flags match MeshPool's static import, so UVs land the same way.
    Geometry LoadModel(const std::string& path)
    {
        Assimp::Importer importer;
        const aiScene*   scene = importer.ReadFile(
            path, aiProcess_CalcTangentSpace | aiProcess_Triangulate |
                      aiProcess_SortByPType | aiProcess_GenNormals |
                      aiProcess_GenUVCoords | aiProcess_JoinIdenticalVertices |
                      aiProcess_GlobalScale | aiProcess_PreTransformVertices);
        Geometry out;
        if (!scene)
        {
            std::cerr << "Failed to load " << path << ": "
                      << importer.GetErrorString() << '\n';
            return out;
        }
        const auto vec = [](const aiVector3D& v) {
            return fra::Vec3(v.x, v.y, v.z);
        };
        for (unsigned m = 0; m < scene->mNumMeshes; ++m)
        {
            const aiMesh* mesh = scene->mMeshes[m];
            const auto base = static_cast<std::uint32_t>(out.vertices.size());
            for (unsigned i = 0; i < mesh->mNumVertices; ++i)
            {
                fra::Vertex v {
                    .position = vec(mesh->mVertices[i]),
                    .color    = fra::Vec3(1.0f),
                    .normal   = vec(mesh->mNormals[i]),
                    .tangent  = fra::Vec3(1.0f, 0.0f, 0.0f),
                    .texCoord = { 0.0f, 0.0f },
                };
                if (mesh->HasTangentsAndBitangents())
                    v.tangent = vec(mesh->mTangents[i]);
                if (mesh->HasTextureCoords(0))
                    v.texCoord = { mesh->mTextureCoords[0][i].x,
                                   mesh->mTextureCoords[0][i].y };
                out.vertices.push_back(v);
            }
            for (unsigned f = 0; f < mesh->mNumFaces; ++f)
            {
                const auto& face = mesh->mFaces[f];
                if (face.mNumIndices != 3)
                    continue;
                for (unsigned k = 0; k < 3; ++k)
                    out.indices.push_back(base + face.mIndices[k]);
            }
        }
        return out;
    }

    /// Grid over (u, v) in [0,1]². The first and last rows/columns are
    /// duplicated, so a closed surface gets a UV seam like an imported model.
    template <typename Position, typename Center>
    Geometry MakeSurface(const int segU, const int segV, const float u0,
                         const float u1, Position&& position, Center&& center)
    {
        Geometry out;
        for (int j = 0; j <= segV; ++j)
        {
            const float v = static_cast<float>(j) / static_cast<float>(segV);
            for (int i = 0; i <= segU; ++i)
            {
                const float     u = u0 + (u1 - u0) * static_cast<float>(i) /
                                             static_cast<float>(segU);
                constexpr float e = 1e-3f;
                // Stay off the poles, where d/du vanishes.
                const float     vd = std::clamp(v, e, 1.0f - e);
                const fra::Vec3 p  = position(u, v);
                const fra::Vec3 du = position(u + e, vd) - position(u - e, vd);
                const fra::Vec3 dv = position(u, vd + e) - position(u, vd - e);
                fra::Vec3       n  = fra::Normalize(fra::Cross(du, dv));
                if (fra::Dot(n, p - center(u, v)) < 0.0f)
                    n = -n;
                out.vertices.push_back(fra::Vertex {
                    .position = p,
                    .color    = fra::Vec3(1.0f),
                    .normal   = n,
                    .tangent  = fra::Normalize(du),
                    .texCoord = { u, v },
                });
            }
        }

        const auto addTriangle =
            [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
                const auto&     va = out.vertices[a];
                const fra::Vec3 face =
                    fra::Cross(out.vertices[b].position - va.position,
                               out.vertices[c].position - va.position);
                if (fra::Length(face) < 1e-9f)
                    return; // degenerate pole triangle
                // Outward faces are counter-clockwise.
                if (fra::Dot(face, va.normal + out.vertices[b].normal +
                                       out.vertices[c].normal) < 0.0f)
                    std::swap(b, c);
                out.indices.insert(out.indices.end(), { a, b, c });
            };
        const auto row = static_cast<std::uint32_t>(segU + 1);
        for (int j = 0; j < segV; ++j)
        {
            for (int i = 0; i < segU; ++i)
            {
                const auto i0 = static_cast<std::uint32_t>(j) * row +
                                static_cast<std::uint32_t>(i);
                addTriangle(i0, i0 + 1, i0 + row);
                addTriangle(i0 + 1, i0 + row + 1, i0 + row);
            }
        }
        return out;
    }

    Geometry MakeTorusKnot()
    {
        const auto curve = [](const float u) {
            const float t = u * 2.0f * kPi;
            const float r = 0.75f + 0.3f * std::cos(3.0f * t);
            return fra::Vec3(r * std::cos(2.0f * t), 0.3f * std::sin(3.0f * t),
                             r * std::sin(2.0f * t));
        };
        const auto position = [curve](const float u, const float v) {
            const fra::Vec3 c = curve(u);
            const fra::Vec3 t =
                fra::Normalize(curve(u + 1e-3f) - curve(u - 1e-3f));
            const fra::Vec3 side =
                fra::Normalize(fra::Cross(t, fra::Vec3(0.0f, 1.0f, 0.0f)));
            const fra::Vec3 up = fra::Cross(side, t);
            const float     a  = v * 2.0f * kPi;
            const float tube   = 0.2f + 0.015f * std::sin(u * 2.0f * kPi * 40);
            return c + (side * std::cos(a) + up * std::sin(a)) * tube;
        };
        return MakeSurface(256, 32, 0.0f, 1.0f, position,
                           [curve](const float u, float) { return curve(u); });
    }

    /// Bumpy sphere, or the longitude range [u0, u1] of it.
    Geometry MakeRock(const float u0, const float u1, const int segU)
    {
        const auto position = [](const float u, const float v) {
            const float     a = u * 2.0f * kPi;
            const float     b = v * kPi;
            const fra::Vec3 d(std::sin(b) * std::cos(a), std::cos(b),
                              std::sin(b) * std::sin(a));
            const float     bump =
                0.12f * std::sin(5.0f * d.x) * std::sin(4.0f * d.y + 1.0f) *
                    std::sin(6.0f * d.z) +
                0.04f * std::sin(17.0f * d.x + 2.0f) * std::sin(13.0f * d.y) *
                    std::sin(15.0f * d.z);
            return d * (1.15f * (1.0f + bump));
        };
        return MakeSurface(segU, 96, u0, u1, position,
                           [](float, float) { return fra::Vec3(0.0f); });
    }

    enum class Simplifier
    {
        Engine,
        Attributes, ///< attribute-aware simplify with only the extra flags
        Permissive,
        Prune,
        PermissivePrune,
        Sloppy
    };

    /// Simplifier::Engine calls the library. The other modes repeat the loop
    /// of MeshLod.cpp with one thing changed, to compare them.
    std::vector<std::vector<std::uint32_t>> BuildLods(
        const Geometry& g, const fra::MeshLodBuildOptions& options,
        const Simplifier mode, const unsigned extraFlags,
        std::vector<float>& errors, std::span<const std::uint8_t> vertexLock)
    {
        errors.clear();
        if (mode == Simplifier::Engine)
            return fra::BuildMeshLodIndexSets(
                g.vertices, g.indices, options, vertexLock);

        unsigned flags = extraFlags;
        if (mode == Simplifier::Permissive ||
            mode == Simplifier::PermissivePrune)
            flags |= meshopt_SimplifyPermissive;
        if (mode == Simplifier::Prune || mode == Simplifier::PermissivePrune)
            flags |= meshopt_SimplifyPrune;

        const bool locked = vertexLock.size() == g.vertices.size();
        std::vector<unsigned char> locks(locked ? g.vertices.size() : 0);
        for (std::size_t i = 0; i < locks.size(); ++i)
            locks[i] = vertexLock[i] ? meshopt_SimplifyVertex_Lock : 0;
        if (locked)
            flags &= ~static_cast<unsigned>(meshopt_SimplifyPrune);

        constexpr std::size_t kAttrs = 5; // uv.xy + normal.xyz
        std::vector<float>    attrs;
        attrs.reserve(g.vertices.size() * kAttrs);
        for (const auto& v : g.vertices)
            attrs.insert(attrs.end(), { v.texCoord.x, v.texCoord.y, v.normal.x,
                                        v.normal.y, v.normal.z });
        const float weights[kAttrs] = {
            options.uvWeight,     options.uvWeight,     options.normalWeight,
            options.normalWeight, options.normalWeight,
        };
        const float* positions = &g.vertices[0].position.x;

        std::vector<std::vector<std::uint32_t>> lods { g.indices };
        errors.push_back(0.0f);
        for (const float ratio : options.ratios)
        {
            const auto target =
                static_cast<std::size_t>(
                    static_cast<double>(g.indices.size()) * ratio) /
                3 * 3;
            if (target < 3 || target >= lods.back().size())
                continue;

            std::vector<std::uint32_t> out(g.indices.size());
            float                      error = 0.0f;
            const std::size_t          written =
                mode == Simplifier::Sloppy
                    ? meshopt_simplifySloppy(
                          out.data(), g.indices.data(), g.indices.size(),
                          positions, g.vertices.size(), sizeof(fra::Vertex),
                          locked ? locks.data() : nullptr, target,
                          options.targetError, &error)
                    : meshopt_simplifyWithAttributes(
                          out.data(), g.indices.data(), g.indices.size(),
                          positions, g.vertices.size(), sizeof(fra::Vertex),
                          attrs.data(), sizeof(float) * kAttrs, weights, kAttrs,
                          locked ? locks.data() : nullptr, target,
                          options.targetError, flags, &error);
            if (written < 3)
                break;
            if (written * 100 > lods.back().size() * 85)
                continue;
            out.resize(written);
            meshopt_optimizeVertexCache(
                out.data(), out.data(), out.size(), g.vertices.size());
            lods.push_back(std::move(out));
            errors.push_back(error);
        }
        return lods;
    }

    /// One drawable piece of the object, with every LOD also uploaded as a
    /// standalone mesh so it can be forced on screen.
    struct Part
    {
        std::vector<fra::Vertex>                vertices;
        std::vector<std::vector<std::uint32_t>> lods;
        /// Relative error meshoptimizer reports; empty for Engine.
        std::vector<float>           errors;
        fra::MeshHandle              autoMesh {};
        std::vector<fra::MeshHandle> forced;
        /// Copy of the object whose impostor threshold is never reached.
        fra::MeshHandle impostorMesh {};
        fra::Vec3       aabbMin { 0.0f };
        fra::Vec3       aabbMax { 0.0f };
    };

    constexpr std::array<fra::Vec4, fra::kMaxLodsPerMesh> kLodColors = { {
        { 0.25f, 0.9f, 0.35f, 1.0f },
        { 0.95f, 0.85f, 0.2f, 1.0f },
        { 1.0f, 0.5f, 0.15f, 1.0f },
        { 0.95f, 0.2f, 0.25f, 1.0f },
    } };

    template <typename... Args>
    std::string Format(const char* fmt, Args... args)
    {
        char buf[192];
        std::snprintf(buf, sizeof(buf), fmt, args...);
        return buf;
    }
} // namespace

class MainApp final : public fra::AbstractApplication
{
  public:
    explicit MainApp(const fra::Ref<fra::ServiceProvider>& serviceProvider) :
        AbstractApplication(serviceProvider)
    {
        auto windowServices = GetMainServiceProvider();
        mMeshPool           = serviceProvider->GetService<fra::MeshPool>();
        mTexturePool        = serviceProvider->GetService<fra::TexturePool>();
        mMaterialPool       = serviceProvider->GetService<fra::MaterialPool>();
        mLightService       = windowServices->GetService<fra::LightService>();
        mWindowOptions      = windowServices->GetService<fra::WindowOptions>();
    }

    void StartUp() override
    {
        if (mPlatform)
            mOverlay.Init(*mRenderer, *mWindow, GetMainServiceProvider());
        mOverlay.SetEnabled(false);
        mOverlay.SetCullDumpExampleName("LodShowcase");

        mCam.window         = mWindow;
        mCam.flattenForward = false; // W flies where the camera looks
        mCam.blockMouse     = [this] {
            return mRenderer->GetUiContext().WantCaptureMouse() ||
                   mOverlay.WantsCaptureMouse();
        };
        mCam.BindInput(*mEventManager);

        mFont = fra::FontAtlas::CreateMsdf(
            *mTexturePool, "./Resources/Fonts/NotoSans-Regular.ttf");
        if (!mFont.Valid())
            std::cerr << "Failed to load NotoSans-Regular.ttf\n";

        mRenderer->ClearProjections();
        mRenderer->SetDebugDrawEnabled(true);

        const auto material = [this](const fra::Vec4& albedo) {
            return GetMainServiceProvider()
                ->GetService<fra::MaterialBuilder>()
                ->SetAlbedoFactor(albedo)
                .SetRoughnessFactor(0.65f)
                .SetMetalnessFactor(0.0f)
                .Build();
        };
        mGroundMaterial = material({ 0.3f, 0.3f, 0.32f, 1.0f });
        mNeutral        = material({ 0.7f, 0.7f, 0.72f, 1.0f });
        mHalfMaterial   = material({ 0.35f, 0.55f, 0.85f, 1.0f });
        for (std::size_t i = 0; i < kLodColors.size(); ++i)
            mLodMaterials[i] = material(kLodColors[i]);

        const auto texture =
            [this](const char* path, fra::TextureColorSpace colorSpace =
                                         fra::TextureColorSpace::Linear) {
                const auto handle =
                    mTexturePool->CreateTextureFromFile(path, colorSpace);
                if (!handle)
                    std::cerr << "Failed to load " << path << '\n';
                return handle;
            };
        auto shipFlags = fra::MaterialFlags::ReceiveShadow;
        fra::SetFlag(shipFlags, fra::MaterialFlags::DoubleSided, true);
        mShipMaterial =
            GetMainServiceProvider()
                ->GetService<fra::MaterialBuilder>()
                ->SetAlbedo(texture("./Resources/player_ship.png",
                                    fra::TextureColorSpace::Srgb))
                .SetNormal(texture("./Resources/player_ship_normal.png"))
                .SetRoughness(texture("./Resources/player_ship_roughness.png"))
                .SetRoughnessFactor(mShipRoughness)
                .SetMetalnessFactor(0.0f)
                .SetFlags(shipFlags)
                .Build();
        mShip = LoadModel("./Resources/ally_ship.glb");
        if (mShip.indices.empty())
            mShape = static_cast<int>(Shape::TorusKnot);

        mGround = FreyaExamples::CreateGroundPlane(
            *mMeshPool, 60.0f, fra::Vec3(0.7f));

        mLightService->AddLight(fra::MakeDirectionalLight(
            fra::Vec3(-0.5f, -0.8f, -0.35f), fra::Vec3(1.0f, 0.96f, 0.9f),
            2.0f));

        buildObject();

        // Free flight starts from the default orbit pose.
        mFreeCamera = false;
        updateCamera();
        placeFreeCamera();
        mFreeCamera    = true;
        mCam.moveSpeed = 4.0f;

        std::cout << "LOD Showcase\n"
                  << "Botão direito olha | WASD anda | Space/Q sobe | "
                     "Ctrl/E desce\n"
                  << "Painel à esquerda controla seleção e geração de LOD\n"
                  << "F1: overlay Freya Debug\n";
    }

    void Update() override
    {
        mOverlay.MarkUpdateStart();
        mOverlay.BeginFrame();

        const float dt = mWindow->GetDeltaTime();

        // Between frames: replaced meshes are not being recorded.
        if (mRebuild)
            buildObject();
        updateImpostor();

        if (!mFreeCamera && mAutoRotate)
            mYaw = std::fmod(mYaw + dt * 20.0f, 360.0f);
        if (!mFreeCamera && mAutoZoom)
        {
            mZoom += dt * 0.08f * mZoomDirection;
            if (mZoom >= 1.0f || mZoom <= 0.0f)
                mZoomDirection = -mZoomDirection;
            mZoom = std::clamp(mZoom, 0.0f, 1.0f);
        }

        if (mFreeCamera)
            mCam.Update(dt);

        // Read by the renderer on every cull, so changes apply immediately.
        mWindowOptions->meshLodPixelRef = mPixelRef;
        mWindowOptions->meshLodStep     = mStep;

        mRenderer->BeginFrame();
        updateCamera();
        updateScene();
        mScene.Upload(*mRenderer);
        if (mWireframe)
            drawWireframe();

        const float cpuFrameMs  = dt * 1000.f;
        const float cpuUpdateMs = mOverlay.ElapsedUpdateMs();
        drawPanel(dt);
        mOverlay.Draw(*mRenderer, *mWindowOptions, cpuFrameMs, cpuUpdateMs,
                      mLightService.get());
        mOverlay.EndFrame(*mRenderer);
    }

  private:
    static constexpr int   kImpostorLod      = fra::kMaxLodsPerMesh;
    static constexpr float kAlwaysImpostorPx = 1e9f;

    struct Shown
    {
        std::size_t part     = 0;
        int         forced   = -1; ///< -1 = GPU picks
        int         lod      = 0;  ///< LOD on screen (estimated when auto)
        float       diameter = 0.0f;
        fra::Mat4   model { 1.0f };
    };

    void buildObject()
    {
        mRebuild = false;
        for (const auto& part : mParts)
        {
            mMeshPool->Destroy(part.autoMesh);
            for (const auto mesh : part.forced)
                mMeshPool->Destroy(mesh);
            mMeshPool->Destroy(part.impostorMesh);
        }
        mParts.clear();
        mScene.Clear();
        mShownKey.clear();
        releaseAtlas(); // destroying the meshes dropped the impostor

        std::vector<Geometry> geometry;
        switch (static_cast<Shape>(mShape))
        {
            case Shape::Ship:
                if (!mShip.indices.empty())
                    geometry.push_back(mShip);
                break;
            case Shape::TorusKnot:
                geometry.push_back(MakeTorusKnot());
                break;
            case Shape::Rock:
                geometry.push_back(MakeRock(0.0f, 1.0f, 192));
                break;
            case Shape::SplitRock:
                geometry.push_back(MakeRock(0.0f, 0.5f, 96));
                geometry.push_back(MakeRock(0.5f, 1.0f, 96));
                break;
        }

        const fra::MeshLodBuildOptions options {
            .ratios           = { mRatios[0], mRatios[1], mRatios[2] },
            .targetError      = mTargetError,
            .minSourceIndices = 3,
            .uvWeight         = mUvWeight,
            .normalWeight     = mNormalWeight,
        };

        std::vector<std::span<const fra::Vertex>> pieces;
        for (const auto& g : geometry)
            pieces.emplace_back(g.vertices);
        auto locks = fra::BuildSharedVertexLocks(pieces);
        if (!mLockBorders)
            for (auto& lock : locks)
                lock.clear();

        for (std::size_t n = 0; n < geometry.size(); ++n)
        {
            auto& g = geometry[n];
            Part  part;
            part.lods =
                BuildLods(g, options, static_cast<Simplifier>(mSimplifier),
                          extraFlags(), part.errors, locks[n]);
            part.autoMesh = mMeshPool->CreateMesh(g.vertices, part.lods);
            for (const auto& lod : part.lods)
                part.forced.push_back(
                    mMeshPool->CreateMesh(g.vertices, std::span(&lod, 1)));
            // Holds LOD3 only, so its shadow is LOD3 like the column before.
            part.impostorMesh = mMeshPool->CreateMesh(
                g.vertices, std::span(&part.lods.back(), 1));
            const auto& mesh = mMeshPool->GetMesh(part.autoMesh);
            part.aabbMin     = mesh.aabbMin;
            part.aabbMax     = mesh.aabbMax;
            part.vertices    = std::move(g.vertices);
            mParts.push_back(std::move(part));
        }
    }

    void releaseAtlas()
    {
        if (mAtlas.albedo)
        {
            mTexturePool->Destroy(mAtlas.albedo);
            mTexturePool->Destroy(mAtlas.normalDepth);
            mTexturePool->Destroy(mAtlas.material);
        }
        mAtlas        = {};
        mRegisteredPx = 0.0f;
        mBakedKey.clear();
    }

    [[nodiscard]] fra::MaterialHandle partMaterial(const std::size_t part) const
    {
        if (static_cast<Shape>(mShape) == Shape::Ship && mTextured)
            return mShipMaterial;
        return part == 0 ? mNeutral : mHalfMaterial;
    }

    /// Bakes the object's LOD4 when what it shows changes, and registers it.
    void updateImpostor()
    {
        if (mParts.empty())
            return;
        const std::vector<float>     key { mTextured ? 1.0f : 0.0f,
                                           mShipRoughness };
        std::vector<fra::MeshHandle> autoMeshes;
        std::vector<fra::MeshHandle> forcedMeshes;
        for (const auto& part : mParts)
        {
            autoMeshes.push_back(part.autoMesh);
            forcedMeshes.push_back(part.impostorMesh);
        }

        if (key != mBakedKey)
        {
            if (mAtlas.albedo)
            {
                mMeshPool->ClearImpostor(autoMeshes.front());
                mMeshPool->ClearImpostor(forcedMeshes.front());
                releaseAtlas();
            }
            mBakedKey = key;

            std::vector<fra::ImpostorBakePart> bake;
            for (std::size_t p = 0; p < mParts.size(); ++p)
                bake.push_back({ .mesh     = mParts[p].autoMesh,
                                 .material = partMaterial(p) });
            fra::ImpostorBaker baker(GetMainServiceProvider());
            const auto         result = baker.Bake(
                bake, { .mode = fra::ImpostorMode::Sphere, .frameSize = 128 });
            if (!result)
                return;
            mAtlas = result->atlas;
            mMeshPool->SetImpostor(forcedMeshes, mAtlas, kAlwaysImpostorPx);
        }

        const float wanted = mImpostor && mAtlas.albedo ? mImpostorPx : 0.0f;
        if (wanted == mRegisteredPx)
            return;
        if (wanted > 0.0f)
            mMeshPool->SetImpostor(autoMeshes, mAtlas, wanted);
        else
            mMeshPool->ClearImpostor(autoMeshes.front());
        mRegisteredPx = wanted;
    }

    [[nodiscard]] unsigned extraFlags() const
    {
        return (mPreserveFolds ? meshopt_SimplifyPreserveFolds : 0u) |
               (mErrorClamped ? meshopt_SimplifyErrorClamped : 0u) |
               (mRegularize ? meshopt_SimplifyRegularizeLight : 0u);
    }

    [[nodiscard]] float distance() const
    {
        return 2.5f * std::pow(48.0f, mZoom); // 2.5 .. 120, logarithmic
    }

    /// Starts free flight from wherever the orbit sliders left the camera.
    void placeFreeCamera()
    {
        const fra::Vec3 dir = fra::Normalize(mTarget - mEye);
        mCam.cameraPos      = mEye;
        mCam.pitch          = std::asin(dir.y) * 180.0f / kPi;
        mCam.yaw            = std::atan2(dir.z, dir.x) * 180.0f / kPi;
    }

    void updateCamera()
    {
        const float aspect =
            static_cast<float>(std::max(mWindowOptions->width, 1u)) /
            static_cast<float>(std::max(mWindowOptions->height, 1u));

        fra::Camera camera {};
        camera.fovRadians = fra::Radians(kFov);
        camera.farPlane   = 500.0f;

        if (mFreeCamera)
        {
            camera.position = mCam.cameraPos;
            camera.target   = mCam.cameraPos + mCam.Forward();
        }
        else
        {
            const float     yaw   = fra::Radians(mYaw);
            const float     pitch = fra::Radians(mPitch);
            const fra::Vec3 toEye(
                std::cos(pitch) * std::sin(yaw), std::sin(pitch),
                std::cos(pitch) * std::cos(yaw));
            const fra::Vec3 right(std::cos(yaw), 0.0f, -std::sin(yaw));
            const float     d = distance();
            // Pan moves the object towards the screen edge (±1 = on it).
            const float halfWidth =
                d * std::tan(camera.fovRadians * 0.5f) * aspect;
            camera.target   = right * (-mPan * halfWidth);
            camera.position = camera.target + toEye * d;
        }
        camera.Apply(*mRenderer);

        mEye    = camera.position;
        mTarget = camera.target;
        mViewProj =
            mRenderer->MakeProjection(
                camera.fovRadians, aspect, camera.nearPlane, camera.farPlane) *
            fra::LookAt(camera.position, camera.target, camera.up);
    }

    /// CPU copy of the metric in CullFrustum.comp: the AABB's screen
    /// rectangle, with edges clipped at the near plane.
    [[nodiscard]] float screenDiameter(const Part&      part,
                                       const fra::Mat4& model) const
    {
        const fra::Mat4          mvp = mViewProj * model;
        std::array<fra::Vec4, 8> corners;
        for (std::size_t i = 0; i < corners.size(); ++i)
            corners[i] =
                mvp *
                fra::Vec4((i & 1) ? part.aabbMax.x : part.aabbMin.x,
                          (i & 2) ? part.aabbMax.y : part.aabbMin.y,
                          (i & 4) ? part.aabbMax.z : part.aabbMin.z, 1.0f);

        fra::Vec2  lo(1e10f);
        fra::Vec2  hi(-1e10f);
        const auto include = [&](const fra::Vec4& clip) {
            if (clip.w <= 0.0f)
                return;
            const float x = clip.x / clip.w * 0.5f + 0.5f;
            const float y = clip.y / clip.w * 0.5f + 0.5f;
            lo            = { std::min(lo.x, x), std::min(lo.y, y) };
            hi            = { std::max(hi.x, x), std::max(hi.y, y) };
        };
        // The window is always ReverseZ: the near plane is z = w.
        for (std::size_t i = 0; i < corners.size(); ++i)
        {
            include(corners[i]);
            for (const std::size_t bit : { 1u, 2u, 4u })
            {
                if (i & bit)
                    continue;
                const auto& a  = corners[i];
                const auto& b  = corners[i | bit];
                const float pa = a.w - a.z;
                const float pb = b.w - b.z;
                if ((pa < 0.0f) == (pb < 0.0f) || pa == pb)
                    continue;
                include(a + (b - a) * (pa / (pa - pb)));
            }
        }
        if (hi.x < lo.x)
            return 0.0f;
        const float w =
            (hi.x - lo.x) * static_cast<float>(mWindowOptions->width);
        const float h =
            (hi.y - lo.y) * static_cast<float>(mWindowOptions->height);
        return std::sqrt(w * w + h * h);
    }

    /// The impostor switches on the whole object, not on each mesh.
    [[nodiscard]] float objectDiameter(const fra::Mat4& model) const
    {
        if (mParts.empty())
            return 0.0f;
        Part whole;
        whole.aabbMin = mParts.front().aabbMin;
        whole.aabbMax = mParts.front().aabbMax;
        for (const auto& part : mParts)
        {
            whole.aabbMin = fra::Min(whole.aabbMin, part.aabbMin);
            whole.aabbMax = fra::Max(whole.aabbMax, part.aabbMax);
        }
        return screenDiameter(whole, model);
    }

    [[nodiscard]] int selectLod(const float diameter, const int lodCount) const
    {
        int   lod       = 0;
        float threshold = std::max(mPixelRef, 1.0f);
        while (lod + 1 < lodCount && diameter < threshold)
        {
            ++lod;
            threshold /= std::max(mStep, 1.01f);
        }
        return lod;
    }

    void updateScene()
    {
        mShown.clear();
        const int       columns = mSideBySide ? kImpostorLod + 1 : 1;
        const float     yaw     = fra::Radians(mYaw);
        const fra::Vec3 right(std::cos(yaw), 0.0f, -std::sin(yaw));

        for (int column = 0; column < columns; ++column)
        {
            const float offset = (static_cast<float>(column) -
                                  static_cast<float>(columns - 1) * 0.5f) *
                                 3.2f;
            const auto  model = fra::Translate(fra::Mat4(1.0f), right * offset);
            const float groupDiameter = objectDiameter(model);
            for (std::size_t p = 0; p < mParts.size(); ++p)
            {
                const auto& part  = mParts[p];
                const int   count = static_cast<int>(part.lods.size());
                Shown       shown {
                    .part   = p,
                    .forced = mSideBySide ? column : mForcedLod - 1,
                    .model  = model,
                };
                if (shown.forced >= 0 && shown.forced < kImpostorLod)
                    shown.forced = std::min(shown.forced, count - 1);
                shown.diameter = screenDiameter(part, model);
                if (shown.forced >= 0)
                    shown.lod = shown.forced;
                else if (mImpostor && groupDiameter < mImpostorPx)
                    shown.lod = kImpostorLod;
                else
                    shown.lod = selectLod(shown.diameter, count);
                mShown.push_back(shown);
            }
        }

        // Rebuild the retained scene only when what it holds changes.
        std::vector<int> key { mColorByLod ? 1 : 0, mGroundVisible ? 1 : 0,
                               mTextured ? 1 : 0, mFleet ? 1 : 0 };
        for (const auto& s : mShown)
            key.insert(key.end(), { s.forced, mColorByLod ? s.lod : 0 });
        const bool moved = mSideBySide && mYaw != mSceneYaw;
        if (key == mShownKey && !moved)
            return;
        mShownKey = std::move(key);
        mSceneYaw = mYaw;

        mScene.Clear();
        std::uint32_t entity = 1;
        const auto    add    = [&](const fra::MeshHandle     mesh,
                                   const fra::MaterialHandle material,
                                   const fra::Mat4&          model) {
            fra::Scene::Instance inst {};
            inst.mesh      = mesh;
            inst.material  = material;
            inst.transform = fra::SceneTransform::FromMatrix(model);
            inst.entityId  = entity++;
            mScene.Add(inst);
        };

        if (mGroundVisible)
            add(mGround, mGroundMaterial,
                fra::Translate(fra::Mat4(1.0f), fra::Vec3(0.0f, -1.5f, 0.0f)));
        for (const auto& s : mShown)
        {
            const auto& part     = mParts[s.part];
            auto        material = s.part == 0 ? mNeutral : mHalfMaterial;
            if (static_cast<Shape>(mShape) == Shape::Ship && mTextured)
                material = mShipMaterial;
            // The impostor shows the baked materials, not the LOD colour.
            if (mColorByLod && s.lod < kImpostorLod)
                material = mLodMaterials[static_cast<std::size_t>(s.lod)];
            auto mesh = part.autoMesh;
            if (s.forced == kImpostorLod)
                mesh = part.impostorMesh;
            else if (s.forced >= 0)
                mesh = part.forced[static_cast<std::size_t>(s.forced)];
            add(mesh, material, s.model);
        }

        // A field of copies behind the object, mostly small on screen.
        for (int row = 1; mFleet && row <= 40; ++row)
        {
            for (int column = -20; column <= 20; ++column)
            {
                const auto model = fra::Translate(
                    fra::Mat4(1.0f),
                    fra::Vec3(static_cast<float>(column) * 4.0f, 0.0f,
                              static_cast<float>(row) * -5.0f));
                for (std::size_t p = 0; p < mParts.size(); ++p)
                    add(mParts[p].autoMesh, partMaterial(p), model);
            }
        }
    }

    void drawWireframe()
    {
        auto& dd = mRenderer->GetDebugDraw();
        for (const auto& s : mShown)
        {
            if (s.lod >= kImpostorLod)
                continue; // a quad, not the mesh
            const auto& part    = mParts[s.part];
            const auto& indices = part.lods[static_cast<std::size_t>(s.lod)];
            const auto  color   = kLodColors[static_cast<std::size_t>(s.lod)];
            for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
            {
                std::array<fra::Vec3, 3> p;
                for (std::size_t k = 0; k < 3; ++k)
                    p[k] = fra::Vec3(
                        s.model *
                        fra::Vec4(part.vertices[indices[i + k]].position, 1.f));
                // The line pass has no depth test: skip back faces.
                if (fra::Dot(fra::Cross(p[1] - p[0], p[2] - p[0]),
                             mEye - p[0]) <= 0.0f)
                    continue;
                dd.Line(p[0], p[1], color);
                dd.Line(p[1], p[2], color);
                dd.Line(p[2], p[0], color);
            }
        }
    }

    void drawPanel(const float dt)
    {
        auto& ui        = mRenderer->GetUiContext();
        ui.Style().font = mFont.Valid() ? &mFont : nullptr;
        ui.Begin(dt, { mWindowOptions->width, mWindowOptions->height });

        fra::UiWindowOpts opts {};
        opts.defaultPos = { 16, 16 };
        if (ui.BeginWindow("lod", "Mesh LOD", { 430, 1040 }, opts))
        {
            const auto      area  = ui.CurrentParent();
            const float     width = area.w - 8;
            const fra::Vec2 slider { width, 14 };
            const fra::Vec2 row { width, 24 };
            // UiContext draws a slider's whole label, which is also its id
            // and so cannot carry the value. Shrink it to nothing and print
            // the value on the line above.
            const auto slide =
                [&](const char* id, float& v, float lo, float hi) {
                    ui.PushStyleVar(fra::UiVar::FontSizeSmall, 0.01f);
                    ui.SliderFloat(id, &v, lo, hi, slider);
                    ui.PopStyleVar();
                };
            const auto value = [&](const char* id, const char* fmt, float& v,
                                   float lo, float hi) {
                ui.Label(Format(fmt, v), 15);
                slide(id, v, lo, hi);
            };

            // Taller than the window: scroll with the mouse wheel.
            ui.BeginScrollView("controls", { width + 8, area.h }, 1640.0f);

            ui.Heading("Objeto");
            constexpr std::array<std::string_view, 4> shapes = {
                "Nave (ally_ship)", "Nó toroidal", "Rocha", "Rocha em 2 malhas"
            };
            if (ui.ComboBox("shape", shapes, &mShape, { width, 30 }))
                mRebuild = true;

            ui.Heading("Seleção (imediato)");
            value("##ref", "pixelRef: %.0f px", mPixelRef, 16.0f, 1024.0f);
            value("##step", "step: %.2f", mStep, 1.01f, 4.0f);
            constexpr std::array<std::string_view, 6> modes = {
                "Automático (GPU)", "Forçar LOD0", "Forçar LOD1",
                "Forçar LOD2",      "Forçar LOD3", "Forçar LOD4 (imposter)"
            };
            ui.ComboBox("mode", modes, &mForcedLod, { width, 30 });
            ui.Checkbox("Lado a lado (LOD0 a LOD4)", &mSideBySide, row);
            ui.Checkbox("Imposter como LOD4", &mImpostor, row);
            value("##imp", "imposter abaixo de: %.0f px", mImpostorPx, 8.0f,
                  256.0f);
            ui.Checkbox("Frota (1640 cópias)", &mFleet, row);

            ui.Heading("Geração (reconstrói)");
            constexpr std::array<std::string_view, 6> simplifiers = {
                "Motor (Permissive+Prune+RegLight)",
                "Base + flags",
                "Permissive",
                "Prune",
                "Permissive + Prune",
                "Sloppy"
            };
            if (ui.ComboBox("simplifier", simplifiers, &mSimplifier,
                            { width, 30 }))
                mRebuild = true;
            ui.Label("Flags (não valem p/ motor e Sloppy)", 14);
            for (const auto& [name, flag] :
                 { std::pair { "PreserveFolds (v1.3)", &mPreserveFolds },
                   std::pair { "ErrorClamped (v1.3)", &mErrorClamped },
                   std::pair { "RegularizeLight", &mRegularize } })
            {
                if (ui.Checkbox(name, flag, row))
                    mRebuild = true;
            }
            if (ui.Checkbox("Travar bordas entre malhas", &mLockBorders, row))
                mRebuild = true;
            value("##r1", "ratio LOD1: %.3f", mRatios[0], 0.01f, 0.95f);
            value("##r2", "ratio LOD2: %.3f", mRatios[1], 0.01f, 0.95f);
            value("##r3", "ratio LOD3: %.3f", mRatios[2], 0.01f, 0.95f);
            value("##err", "targetError: %.3f", mTargetError, 0.001f, 0.5f);
            value("##uv", "uvWeight: %.2f", mUvWeight, 0.0f, 4.0f);
            value("##nw", "normalWeight: %.2f", mNormalWeight, 0.0f, 4.0f);
            if (ui.Button("Reconstruir LODs", { width, 30 }))
                mRebuild = true;

            ui.Heading("Câmera");
            if (ui.Checkbox("Câmera livre", &mFreeCamera, row) && mFreeCamera)
                placeFreeCamera();
            if (mFreeCamera)
            {
                ui.Label("Botão direito olha, WASD anda", 14);
                ui.Label("Space/Q sobe, Ctrl/E desce", 14);
                value("##speed", "velocidade: %.1f", mCam.moveSpeed, 0.5f,
                      40.0f);
                ui.Label(Format("distância: %.1f", fra::Length(mEye)), 15);
            }
            else
            {
                ui.Label(Format("distância: %.1f", distance()), 15);
                slide("##zoom", mZoom, 0.0f, 1.0f);
                value("##yaw", "giro: %.0f graus", mYaw, 0.0f, 360.0f);
                value("##pitch", "elevação: %.0f graus", mPitch, -10.0f, 70.0f);
                value("##pan", "deslocar para a borda: %.2f", mPan, -1.3f,
                      1.3f);
                ui.Checkbox("Girar", &mAutoRotate, row);
                ui.Checkbox("Aproximar e afastar", &mAutoZoom, row);
            }

            ui.Heading("Visualização");
            ui.Checkbox("Textura (nave)", &mTextured, row);
            // The map averages 0.24, a glossy coat that reflects over the
            // paint; scale it up to matte the hull.
            ui.Label(Format("roughness da nave: x%.2f", mShipRoughness), 15);
            const float roughness = mShipRoughness;
            slide("##rough", mShipRoughness, 0.5f, 5.0f);
            if (mShipRoughness != roughness)
                fra::MaterialBuilder::Edit(mMaterialPool, mShipMaterial)
                    .SetRoughnessFactor(mShipRoughness)
                    .Apply();
            ui.Checkbox("Wireframe", &mWireframe, row);
            ui.Checkbox("Pintar pela cor do LOD", &mColorByLod, row);
            ui.Checkbox("Chão", &mGroundVisible, row);
            bool shadows =
                mRenderer->GetShadowQuality() != fra::ShadowQuality::Off;
            if (ui.Checkbox("Sombras", &shadows, row))
                mRenderer->SetShadowQuality(shadows ? fra::ShadowQuality::High
                                                    : fra::ShadowQuality::Off);
            ui.EndScrollView();
        }
        ui.EndWindow();

        opts.defaultPos = { 1470, 16 };
        if (ui.BeginWindow("lod_stats", "Na tela", { 434, 640 }, opts))
        {
            for (std::size_t p = 0; p < mParts.size(); ++p)
            {
                const auto& lods = mParts[p].lods;
                if (mParts.size() > 1)
                    ui.Label(Format("Malha %zu", p + 1), 16);
                for (std::size_t i = 0; i < lods.size(); ++i)
                {
                    const auto& color = kLodColors[i];
                    ui.LabelColored(
                        Format("LOD%zu: %zu triângulos (%.1f%%)", i,
                               lods[i].size() / 3,
                               100.0 * static_cast<double>(lods[i].size()) /
                                   static_cast<double>(lods[0].size())),
                        color, 15);
                }
            }
            for (std::size_t p = 0; p < mParts.size(); ++p)
            {
                const auto& errors = mParts[p].errors;
                for (std::size_t i = 1; i < errors.size(); ++i)
                    ui.Label(Format("erro LOD%zu: %.2f%%", i,
                                    100.0 * static_cast<double>(errors[i])),
                             14);
            }
            ui.Separator();
            float threshold = mPixelRef;
            for (int i = 1; i < static_cast<int>(fra::kMaxLodsPerMesh); ++i)
            {
                ui.Label(Format("LOD%d abaixo de %.0f px", i, threshold), 15);
                threshold /= mStep;
            }
            if (mImpostor)
                ui.Label(
                    Format("LOD4 (imposter) abaixo de %.0f px", mImpostorPx),
                    15);
            ui.Separator();
            for (std::size_t p = 0; p < mParts.size(); ++p)
            {
                const int last  = static_cast<int>(mParts[p].lods.size()) - 1;
                const int asked = mSideBySide ? 3 : mForcedLod - 1;
                if (asked > last && asked < kImpostorLod)
                    ui.LabelColored(Format("LOD%d não existe: mostrando LOD%d",
                                           asked, last),
                                    kLodColors[3], 17);
            }
            // The GPU does not report its choice; this repeats its formula.
            const std::size_t shownCount =
                std::min(mShown.size(), mParts.size());
            for (std::size_t i = 0; i < shownCount && !mSideBySide; ++i)
            {
                const auto& shown = mShown[i];
                ui.Label(
                    Format("diâmetro %.0f px: LOD%d%s", shown.diameter,
                           shown.lod,
                           shown.forced < 0 ? " (estimado)" : " (forçado)"),
                    17);
            }
        }
        ui.EndWindow();
        ui.End();
    }

    fra::Ref<fra::MeshPool>      mMeshPool;
    fra::Ref<fra::TexturePool>   mTexturePool;
    fra::Ref<fra::MaterialPool>  mMaterialPool;
    fra::Ref<fra::LightService>  mLightService;
    fra::Ref<fra::WindowOptions> mWindowOptions;

    fra::MeshHandle                                       mGround {};
    fra::MaterialHandle                                   mGroundMaterial {};
    fra::MaterialHandle                                   mNeutral {};
    fra::MaterialHandle                                   mHalfMaterial {};
    fra::MaterialHandle                                   mShipMaterial {};
    Geometry                                              mShip;
    std::array<fra::MaterialHandle, fra::kMaxLodsPerMesh> mLodMaterials {};

    std::vector<Part>  mParts;
    std::vector<Shown> mShown;
    std::vector<int>   mShownKey;
    fra::Scene         mScene;
    fra::Mat4          mViewProj { 1.0f };
    fra::Vec3          mEye { 0.0f };
    fra::Vec3          mTarget { 0.0f };

    int   mShape         = 0;
    int   mSimplifier    = 0;
    bool  mPreserveFolds = false;
    bool  mErrorClamped  = false;
    bool  mRegularize    = false;
    bool  mRebuild       = false;
    int   mForcedLod     = 0; ///< 0 = automatic, 1..5 = LOD0..4
    bool  mSideBySide    = false;
    float mPixelRef      = 128.0f;
    float mStep          = 1.75f;
    float mRatios[3]     = { 0.22f, 0.08f, 0.03f };
    float mTargetError   = 0.075f;
    float mUvWeight      = 1.0f;
    float mNormalWeight  = 0.5f;
    float mZoom          = 0.15f;
    float mZoomDirection = 1.0f;
    float mYaw           = 30.0f;
    float mSceneYaw      = 0.0f;
    float mPitch         = 20.0f;
    float mPan           = 0.0f;
    bool  mAutoRotate    = false;
    bool  mAutoZoom      = false;
    bool  mWireframe     = false;
    bool  mColorByLod    = false;
    bool  mTextured      = true;
    float mShipRoughness = 3.5f;
    bool  mImpostor      = true;
    bool  mFleet         = false;
    float mRegisteredPx  = 0.0f; ///< on the auto mesh; 0 = none
    float mImpostorPx    = 24.0f;

    fra::ImpostorAtlas mAtlas;
    std::vector<float> mBakedKey;
    bool               mGroundVisible = true;
    bool               mLockBorders   = true;
    bool               mFreeCamera    = true;

    fra::FontAtlas              mFont;
    FreyaExamples::DebugOverlay mOverlay;
    FreyaExamples::FlyCam       mCam;
};

int main(int, const char**)
{
    return fra::RunApp<MainApp>(
        [](fra::WindowOptionsBuilder& o) {
            o.SetTitle("LOD Showcase")
                .SetWidth(1600)
                .SetHeight(900)
                .SetFullscreen(false)
                .SetVSync(true)
                .WithReverseZ()
                .SetIblIntensity(0.6f)
                .SetShadowQuality(fra::ShadowQuality::High)
                .SetEnableBloom(false);
        },
        [](skr::LoggingExtension& l) {
            FreyaExamples::ConfigureLogging(l, "LodShowcase.log");
        });
}
