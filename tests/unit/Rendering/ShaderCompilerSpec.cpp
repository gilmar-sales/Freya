#include <Freya/Asset/ShaderCompiler.hpp>
#include <Freya/WindowOptions.hpp>

#include "Freya/Asset/ShaderLibrary.hpp"
#include "Freya/Core/Platform/WindowConfigContext.hpp"
#include "Freya/EngineOptions.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace
{
    constexpr std::uint32_t kSpirvMagic = 0x07230203u;

    constexpr const char* kFragment = R"(#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(1.0); }
)";

    /// Fresh directory under the system temp dir, removed on destruction.
    class TempDir
    {
      public:
        TempDir()
        {
            const auto* info =
                ::testing::UnitTest::GetInstance()->current_test_info();
            mPath = fs::temp_directory_path() / "FreyaShaderCompilerSpec" /
                    (std::string(info->test_suite_name()) + "_" + info->name());
            fs::remove_all(mPath);
            fs::create_directories(mPath);
        }

        ~TempDir()
        {
            std::error_code ec;
            fs::remove_all(mPath, ec);
        }

        const fs::path& Path() const { return mPath; }

        fs::path Write(const fs::path& relative, const std::string& text) const
        {
            const auto path = mPath / relative;
            fs::create_directories(path.parent_path());
            std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
            return path;
        }

      private:
        fs::path mPath;
    };

    /// Pushes @p path's modification time forward so a rewrite is always
    /// seen as a change, even on file systems with coarse timestamps.
    void Touch(const fs::path& path, int seconds)
    {
        fs::last_write_time(
            path, fs::last_write_time(path) + std::chrono::seconds(seconds));
    }

    bool HasDependency(const fra::ShaderCompileResult& result,
                       const std::string&              fileName)
    {
        return std::ranges::any_of(result.dependencies, [&](const auto& p) {
            return p.filename() == fileName;
        });
    }

#define REQUIRE_SHADERC()                                                      \
    if (!fra::ShaderCompiler::IsAvailable())                                   \
    GTEST_SKIP() << "built with FREYA_ENABLE_SHADER_COMPILER=OFF"
} // namespace

TEST(ShaderCompiler, StageFromPath)
{
    using fra::ShaderStage;
    using SC = fra::ShaderCompiler;

    EXPECT_EQ(SC::StageFromPath("a/b.vert"), ShaderStage::Vertex);
    EXPECT_EQ(SC::StageFromPath("b.frag"), ShaderStage::Fragment);
    EXPECT_EQ(SC::StageFromPath("b.comp"), ShaderStage::Compute);
    EXPECT_EQ(SC::StageFromPath("b.geom"), ShaderStage::Geometry);
    EXPECT_EQ(SC::StageFromPath("b.tesc"), ShaderStage::TessControl);
    EXPECT_EQ(SC::StageFromPath("b.tese"), ShaderStage::TessEvaluation);
    EXPECT_EQ(SC::StageFromPath("b.FRAG"), ShaderStage::Fragment);
    EXPECT_EQ(SC::StageFromPath("b.frag.glsl"), ShaderStage::Fragment);
    EXPECT_EQ(SC::StageFromPath("b.frag.spv"), ShaderStage::Infer);
    EXPECT_EQ(SC::StageFromPath("b.inc"), ShaderStage::Infer);

    EXPECT_TRUE(SC::IsSourcePath("Post/glow.frag"));
    EXPECT_FALSE(SC::IsSourcePath("Post/glow.frag.spv"));
}

TEST(ShaderCompiler, CompilesInMemorySource)
{
    REQUIRE_SHADERC();
    fra::ShaderCompiler compiler;

    const auto result = compiler.Compile(
        kFragment, "inline", { .stage = fra::ShaderStage::Fragment });

    ASSERT_TRUE(result) << result.diagnostics;
    EXPECT_EQ(result.spirv.front(), kSpirvMagic);
    EXPECT_EQ(result.errorCount, 0u);
}

TEST(ShaderCompiler, InfersStageFromPragma)
{
    REQUIRE_SHADERC();
    fra::ShaderCompiler compiler;

    const auto withPragma = compiler.Compile(
        std::string("#version 450\n#pragma shader_stage(compute)\n"
                    "layout(local_size_x = 1) in;\nvoid main() {}\n"),
        "inline");
    EXPECT_TRUE(withPragma) << withPragma.diagnostics;

    const auto withoutStage = compiler.Compile(kFragment, "inline");
    EXPECT_FALSE(withoutStage);
    EXPECT_GT(withoutStage.errorCount, 0u);
}

TEST(ShaderCompiler, ReportsErrors)
{
    REQUIRE_SHADERC();
    fra::ShaderCompiler compiler;

    const auto result =
        compiler.Compile("#version 450\nvoid main() { x; }\n", "broken.frag");

    EXPECT_FALSE(result);
    EXPECT_TRUE(result.spirv.empty());
    EXPECT_GT(result.errorCount, 0u);
    EXPECT_NE(result.diagnostics.find("broken.frag"), std::string::npos)
        << result.diagnostics;
}

TEST(ShaderCompiler, AppliesDefines)
{
    REQUIRE_SHADERC();
    fra::ShaderCompiler compiler;

    constexpr const char* source = R"(#version 450
#ifndef REQUIRED
#error REQUIRED not defined
#endif
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(VALUE); }
)";

    const auto ok = compiler.Compile(
        source, "defines.frag",
        { .defines = { { "REQUIRED", "" }, { "VALUE", "0.5" } } });
    EXPECT_TRUE(ok) << ok.diagnostics;

    const auto missing = compiler.Compile(source, "defines.frag");
    EXPECT_FALSE(missing);
}

TEST(ShaderCompiler, ResolvesIncludesAndRecordsDependencies)
{
    REQUIRE_SHADERC();
    TempDir dir;
    dir.Write("Include/color.inc",
              "#include \"nested.inc\"\nvec4 Color() { return Nested(); }\n");
    dir.Write("Include/nested.inc", "vec4 Nested() { return vec4(1.0); }\n");
    dir.Write("Local/local.inc", "float Local() { return 1.0; }\n");
    const auto main = dir.Write("Local/main.frag", R"(#version 450
#extension GL_GOOGLE_include_directive : require
#include "local.inc"
#include <Include/color.inc>
layout(location = 0) out vec4 outColor;
void main() { outColor = Color() * Local(); }
)");

    fra::ShaderCompiler compiler;
    const auto          result =
        compiler.CompileFile(main, { .includeDirs = { dir.Path() } });

    ASSERT_TRUE(result) << result.diagnostics;
    ASSERT_FALSE(result.dependencies.empty());
    EXPECT_EQ(result.dependencies.front().filename(), "main.frag");
    EXPECT_TRUE(HasDependency(result, "local.inc"));
    EXPECT_TRUE(HasDependency(result, "color.inc"));
    EXPECT_TRUE(HasDependency(result, "nested.inc"));
}

TEST(ShaderCompiler, MissingIncludeFails)
{
    REQUIRE_SHADERC();
    TempDir    dir;
    const auto main = dir.Write("main.frag", R"(#version 450
#extension GL_GOOGLE_include_directive : require
#include "does_not_exist.inc"
void main() {}
)");

    fra::ShaderCompiler compiler;
    const auto          result = compiler.CompileFile(main);

    EXPECT_FALSE(result);
    EXPECT_NE(result.diagnostics.find("does_not_exist.inc"), std::string::npos)
        << result.diagnostics;
}

TEST(ShaderCompiler, MissingFileFails)
{
    fra::ShaderCompiler compiler;
    const auto          result =
        compiler.CompileFile("definitely/not/here/missing.frag");
    EXPECT_FALSE(result);
    EXPECT_FALSE(result.diagnostics.empty());
}

TEST(ShaderCompiler, WriteSpirvRoundTrips)
{
    REQUIRE_SHADERC();
    TempDir             dir;
    fra::ShaderCompiler compiler;

    const auto result = compiler.Compile(
        kFragment, "inline", { .stage = fra::ShaderStage::Fragment });
    ASSERT_TRUE(result);

    const auto path = dir.Path() / "out" / "inline.frag.spv";
    ASSERT_TRUE(fra::ShaderCompiler::WriteSpirv(path, result.spirv));
    EXPECT_EQ(fs::file_size(path), result.spirv.size() * sizeof(std::uint32_t));
}

// Every stock shader must also build through the runtime path, with the
// same include setup cmake/CompileShaders.cmake gives glslc.
TEST(ShaderCompiler, CompilesEveryStockShader)
{
    REQUIRE_SHADERC();
    const fs::path root = FREYA_SHADER_SOURCE_DIR;
    ASSERT_TRUE(fs::is_directory(root)) << root;

    fra::ShaderCompiler compiler;
    std::size_t         count = 0;
    for (const auto& entry : fs::recursive_directory_iterator(root))
    {
        if (!entry.is_regular_file() ||
            !fra::ShaderCompiler::IsSourcePath(entry.path()))
            continue;

        const auto result = compiler.CompileFile(
            entry.path(), { .includeDirs = { root, root / "Include" } });
        EXPECT_TRUE(result) << entry.path() << "\n" << result.diagnostics;
        ++count;
    }
    EXPECT_GT(count, 0u);
}

namespace
{
    struct LibraryFixture
    {
        explicit LibraryFixture(const TempDir& dir, bool hotReload = true)
        {
            auto window         = skr::MakeArc<fra::WindowOptions>();
            window->shaderRoot  = (dir.Path() / "spv").string();

            auto engine               = skr::MakeArc<fra::EngineOptions>();
            engine->windowDefaults    = window;
            engine->shaderSourceRoot  = (dir.Path() / "src").string();
            engine->shaderHotReload   = hotReload;

            auto loggerOptions          = skr::MakeArc<skr::LoggerOptions>();
            loggerOptions->asyncEnabled = false;

            library = skr::MakeArc<fra::ShaderLibrary>(
                skr::MakeArc<fra::ShaderCompiler>(), engine,
                skr::MakeArc<skr::Logger<fra::ShaderLibrary>>(loggerOptions));
            spvRoot = window->shaderRoot;
        }

        /// PollChanges is throttled; wait out the interval first.
        bool Poll() const
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            return library->PollChanges();
        }

        skr::Arc<fra::ShaderLibrary> library;
        std::string                  spvRoot;
    };
} // namespace

TEST(ShaderLibrary, CompilesSourceInPlaceOfSpv)
{
    REQUIRE_SHADERC();
    TempDir dir;
    dir.Write("src/Post/tint.frag", kFragment);
    LibraryFixture fx(dir);

    // The .spv does not exist; the GLSL in the source root is used.
    const auto spirv = fx.library->Load(fx.spvRoot + "/Post/tint.frag.spv");
    ASSERT_FALSE(spirv.empty());
    EXPECT_EQ(spirv.front(), kSpirvMagic);
}

TEST(ShaderLibrary, LoadsSpvBinaryAndRejectsGarbage)
{
    REQUIRE_SHADERC();
    TempDir             dir;
    fra::ShaderCompiler compiler;
    const auto          compiled = compiler.Compile(
        kFragment, "inline", { .stage = fra::ShaderStage::Fragment });
    ASSERT_TRUE(compiled);
    ASSERT_TRUE(fra::ShaderCompiler::WriteSpirv(
        dir.Path() / "spv/Other/plain.frag.spv", compiled.spirv));
    dir.Write("spv/Other/garbage.frag.spv", "not spirv!");
    LibraryFixture fx(dir);

    EXPECT_EQ(fx.library->Load(fx.spvRoot + "/Other/plain.frag.spv"),
              compiled.spirv);
    EXPECT_TRUE(
        fx.library->Load(fx.spvRoot + "/Other/garbage.frag.spv").empty());
    EXPECT_TRUE(
        fx.library->Load(fx.spvRoot + "/Other/missing.frag.spv").empty());
}

TEST(ShaderLibrary, HotReloadPicksUpIncludeChanges)
{
    REQUIRE_SHADERC();
    TempDir dir;
    dir.Write("src/Include/value.inc", "#define VALUE 1.0\n");
    dir.Write("src/Post/value.frag", R"(#version 450
#extension GL_GOOGLE_include_directive : require
#include "Include/value.inc"
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(VALUE); }
)");
    LibraryFixture fx(dir);
    const auto     request = fx.spvRoot + "/Post/value.frag.spv";

    const auto first = fx.library->Load(request);
    ASSERT_FALSE(first.empty());
    EXPECT_FALSE(fx.Poll()) << "nothing changed yet";

    const auto inc = dir.Write("src/Include/value.inc", "#define VALUE 0.25\n");
    Touch(inc, 2);
    EXPECT_TRUE(fx.Poll());

    const auto second = fx.library->Load(request);
    ASSERT_FALSE(second.empty());
    EXPECT_NE(first, second);
    EXPECT_FALSE(fx.Poll()) << "change already consumed";
}

TEST(ShaderLibrary, BrokenEditKeepsLastGoodSpirv)
{
    REQUIRE_SHADERC();
    TempDir        dir;
    const auto     src = dir.Write("src/Post/edit.frag", kFragment);
    LibraryFixture fx(dir);
    const auto     request = fx.spvRoot + "/Post/edit.frag.spv";

    const auto good = fx.library->Load(request);
    ASSERT_FALSE(good.empty());

    dir.Write("src/Post/edit.frag", "#version 450\nvoid main() { oops; }\n");
    Touch(src, 2);
    EXPECT_FALSE(fx.Poll()) << "a failed compile must not trigger a rebuild";
    EXPECT_EQ(fx.library->Load(request), good);

    dir.Write("src/Post/edit.frag", R"(#version 450
layout(location = 0) out vec4 outColor;
void main() { outColor = vec4(0.5); }
)");
    Touch(src, 4);
    EXPECT_TRUE(fx.Poll());
    EXPECT_NE(fx.library->Load(request), good);
}

TEST(ShaderLibrary, PollIsInertWithoutHotReload)
{
    REQUIRE_SHADERC();
    TempDir        dir;
    const auto     src = dir.Write("src/Post/off.frag", kFragment);
    LibraryFixture fx(dir, /*hotReload=*/false);

    ASSERT_FALSE(fx.library->Load(fx.spvRoot + "/Post/off.frag.spv").empty());
    Touch(src, 2);
    EXPECT_FALSE(fx.Poll());
    EXPECT_TRUE(fx.library->ReloadAll());
}

TEST(ShaderLibrary, AcceptsGlslPathsUnderShaderRoot)
{
    REQUIRE_SHADERC();
    TempDir dir;
    dir.Write("spv/Custom/beside_spv.frag", kFragment);
    dir.Write("src/Custom/only_in_source.frag", kFragment);
    LibraryFixture fx(dir);

    EXPECT_FALSE(
        fx.library->Load(fx.spvRoot + "/Custom/beside_spv.frag").empty());
    EXPECT_FALSE(
        fx.library->Load(fx.spvRoot + "/Custom/only_in_source.frag").empty());
}
