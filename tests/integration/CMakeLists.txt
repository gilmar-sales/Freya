option(FREYA_BUILD_GPU_TESTS
        "Build Freya GPU integration tests (requires Vulkan ICD)" OFF)

if (NOT FREYA_BUILD_GPU_TESTS)
    return()
endif ()

if (NOT TARGET nlohmann_json::nlohmann_json)
    include(FetchContent)
    FetchContent_Declare(
            nlohmann_json
            GIT_REPOSITORY https://github.com/nlohmann/json.git
            GIT_TAG v3.11.3
            GIT_SHALLOW TRUE)
    freya_make_available(nlohmann_json)
endif ()

add_executable(FreyaGpuTests
        Rendering/ApplicationTeardownSpec.cpp
        Rendering/GpuCullSpec.cpp
        Rendering/ImpostorBakeSpec.cpp
        Rendering/ImpostorDrawSpec.cpp
        Rendering/MeshLodDrawSpec.cpp
        Rendering/AssetStatsSpec.cpp
        Rendering/MeshPoolConcurrencySpec.cpp
        Rendering/ModelImportSpec.cpp
        Rendering/SkinnedImportSpec.cpp
        Rendering/PipelineCacheSpec.cpp
        Rendering/DeviceRecreationSpec.cpp
        Rendering/SwapChainResizeSpec.cpp
        Rendering/TexturePoolConcurrencySpec.cpp
        Rendering/TextureStreamingSpec.cpp
        Rendering/UpscalerSpec.cpp
        Rendering/AutoExposureSpec.cpp
        Rendering/VolumetricFogSpec.cpp
        Rendering/SsrSpec.cpp
        Rendering/ViewportCaptureSpec.cpp
        Rendering/AmbientSpec.cpp
        Rendering/PbrLightingSpec.cpp
        Rendering/GpuAnimCacheSpec.cpp
        Rendering/BorderlessWindowSpec.cpp
        Rendering/PlatformWindowSpec.cpp
        Rendering/SharedWindowsSpec.cpp
        Rendering/TransmissionSpec.cpp
        Rendering/TerrainSpec.cpp
        Rendering/StaticInstancesSpec.cpp
        Rendering/ShaderPassSpec.cpp
        Rendering/ComputeSpec.cpp
        Rendering/AtmosphereSpec.cpp
        Rendering/FrameSyncSpec.cpp
        Support/HeadlessTests.cpp
        ${PROJECT_SOURCE_DIR}/Examples/Common/src/CullFrameDumpIo.cpp)

target_compile_features(FreyaGpuTests PRIVATE cxx_std_26)
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(FreyaGpuTests PRIVATE -freflection)
endif ()

target_include_directories(FreyaGpuTests PRIVATE
        ${PROJECT_SOURCE_DIR}/include
        ${PROJECT_SOURCE_DIR}/src
        ${PROJECT_SOURCE_DIR}/Examples/Common/include)

target_compile_definitions(FreyaGpuTests PRIVATE
        FREYA_SHADER_ROOT="${CMAKE_BINARY_DIR}/Resources/Shaders"
        FREYA_GPU_FIXTURE_ROOT="${PROJECT_SOURCE_DIR}/tests/fixtures/gpu_cull"
        FREYA_SKINNED_FIXTURE_ROOT="${PROJECT_SOURCE_DIR}/tests/fixtures/skinned_rig"
        FREYA_PASS_FIXTURE_ROOT="${PROJECT_SOURCE_DIR}/tests/fixtures/shader_pass"
        FREYA_COMPUTE_FIXTURE_ROOT="${PROJECT_SOURCE_DIR}/tests/fixtures/compute")

target_link_libraries(FreyaGpuTests PRIVATE
        GTest::gtest_main
        Freya::Internal
        nlohmann_json::nlohmann_json
        SDL3::SDL3
        Vulkan::Vulkan)

target_precompile_headers(FreyaGpuTests PRIVATE
        <vulkan/vulkan.hpp>
        <Freya/Config.hpp>)

add_dependencies(FreyaGpuTests Shaders)
freya_copy_runtime_dlls(FreyaGpuTests)
gtest_discover_tests(FreyaGpuTests PROPERTIES LABELS "integration;gpu")
