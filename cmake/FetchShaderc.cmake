# FetchShaderc.cmake
# ---------------------------------------------------------------------------
# Builds shaderc (and its glslang / SPIRV-Tools / SPIRV-Headers dependencies)
# from source with FetchContent, so the runtime GLSL compiler links with the
# same toolchain as Freya (the Vulkan SDK ships MSVC-built shaderc libraries,
# which MinGW GCC cannot link statically).
#
# The pins follow shaderc's own DEPS file for the chosen release: shaderc
# v2026.4 builds against glslang and SPIRV-Tools vulkan-sdk-1.4.363.0 and the
# SPIRV-Headers commit below.
#
# Defines the `shaderc` static library target (public headers in
# <shaderc/shaderc.hpp>).
# ---------------------------------------------------------------------------

include(FetchContent)

# Third-party sub-projects: no tests, tools, examples, install rules or -Werror.
set(SHADERC_SKIP_TESTS ON CACHE BOOL "" FORCE)
set(SHADERC_SKIP_EXAMPLES ON CACHE BOOL "" FORCE)
set(SHADERC_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
# Install rules stay ON: shaderc forwards its skip flag to glslang as the
# string "$<NOT:...>", which if() always treats as true, so glslang installs
# regardless. Skipping SPIRV-Tools' install rules then breaks glslang's
# export set ("requires target SPIRV-Tools-opt that is not in any export
# set"). Freya never installs these targets, so the rules are inert.
set(SHADERC_SKIP_INSTALL OFF CACHE BOOL "" FORCE)
set(SHADERC_SKIP_COPYRIGHT_CHECK ON CACHE BOOL "" FORCE)
set(SHADERC_ENABLE_WERROR_COMPILE OFF CACHE BOOL "" FORCE)
set(SHADERC_ENABLE_WGSL_OUTPUT OFF CACHE BOOL "" FORCE)
# fra::ShaderCompiler is GLSL-only; glslang deprecates its HLSL front-end.
set(SHADERC_ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(SPIRV_SKIP_TESTS ON CACHE BOOL "" FORCE)
set(SPIRV_SKIP_EXECUTABLES ON CACHE BOOL "" FORCE)
set(SPIRV_WERROR OFF CACHE BOOL "" FORCE)
set(SPIRV_HEADERS_SKIP_EXAMPLES ON CACHE BOOL "" FORCE)
set(SPIRV_HEADERS_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SPIRV_HEADERS_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(ENABLE_CTEST OFF CACHE BOOL "" FORCE)

# The dependencies are only downloaded here. shaderc's third_party/CMakeLists
# adds them itself (with warnings suppressed) through the SHADERC_*_DIR
# variables. A SOURCE_SUBDIR without a CMakeLists.txt makes
# FetchContent_MakeAvailable populate the source tree without adding it.
FetchContent_Declare(
        spirv_headers
        GIT_REPOSITORY "https://github.com/KhronosGroup/SPIRV-Headers.git"
        GIT_TAG "04fd3caa1e8267e4d95c806cad901181728e1006"
        SOURCE_SUBDIR _populate_only
)
FetchContent_Declare(
        spirv_tools
        GIT_REPOSITORY "https://github.com/KhronosGroup/SPIRV-Tools.git"
        GIT_TAG "vulkan-sdk-1.4.363.0"
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR _populate_only
)
FetchContent_Declare(
        glslang
        GIT_REPOSITORY "https://github.com/KhronosGroup/glslang.git"
        GIT_TAG "vulkan-sdk-1.4.363.0"
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR _populate_only
)
FetchContent_MakeAvailable(spirv_headers spirv_tools glslang)

set(SHADERC_SPIRV_HEADERS_DIR "${spirv_headers_SOURCE_DIR}" CACHE STRING "" FORCE)
set(SHADERC_SPIRV_TOOLS_DIR "${spirv_tools_SOURCE_DIR}" CACHE STRING "" FORCE)
set(SHADERC_GLSLANG_DIR "${glslang_SOURCE_DIR}" CACHE STRING "" FORCE)

# EXCLUDE_FROM_ALL: only what Freya links (the static `shaderc` target and its
# dependencies) is built; shaderc_shared and friends are skipped.
FetchContent_Declare(
        shaderc
        GIT_REPOSITORY "https://github.com/google/shaderc.git"
        GIT_TAG "v2026.4"
        GIT_SHALLOW TRUE
        EXCLUDE_FROM_ALL
)
# Built with -O2 -g0 in Debug (see FreyaDependencies.cmake): debug info for
# glslang + SPIRV-Tools would add ~700 MB to every Debug executable.
include(FreyaDependencies)
freya_make_available(shaderc)

if (NOT TARGET shaderc)
    message(FATAL_ERROR "FetchShaderc: the shaderc target was not created")
endif ()
