cmake_minimum_required(VERSION 3.29)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(Freya LANGUAGES CXX VERSION 0.72.0)

if (WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_options(
            $<$<COMPILE_LANGUAGE:CXX>:-D__cpp_lib_constexpr_exceptions=0>)
endif ()

# Nothing in Freya or its dependencies uses C++20 modules. With C++26 + Ninja
# CMake would otherwise run a dependency scan (an extra preprocessor pass) for
# every C++ source, and the scan flags (-fmodules-ts, -fdeps-format) make
# ccache refuse to cache the compile.
if (NOT DEFINED CMAKE_CXX_SCAN_FOR_MODULES)
    set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
endif ()

if (${CMAKE_CURRENT_SOURCE_DIR} STREQUAL ${CMAKE_SOURCE_DIR})
    find_program(FREYA_CCACHE_PROGRAM ccache)
    if (FREYA_CCACHE_PROGRAM)
      message(STATUS "Using ccache: ${FREYA_CCACHE_PROGRAM}")
      # Precompiled headers (Freya, SDL, tests) are only cacheable with these
      # sloppiness flags; ccache >= 4.8 accepts settings on its command line.
      set(_freya_ccache_launcher "${FREYA_CCACHE_PROGRAM}")
      execute_process(COMMAND "${FREYA_CCACHE_PROGRAM}" --version
                      OUTPUT_VARIABLE _freya_ccache_version_out
                      ERROR_QUIET)
      if (_freya_ccache_version_out MATCHES "ccache version ([0-9]+\\.[0-9]+)"
          AND CMAKE_MATCH_1 VERSION_GREATER_EQUAL 4.8)
        list(APPEND _freya_ccache_launcher
             "sloppiness=pch_defines,time_macros,include_file_mtime,include_file_ctime")
      endif ()
      get_filename_component(_heimdall_c_compiler_name "${CMAKE_C_COMPILER}" NAME)
      get_filename_component(_heimdall_cxx_compiler_name "${CMAKE_CXX_COMPILER}"
                             NAME)
      if (NOT CMAKE_C_COMPILER_LAUNCHER AND NOT _heimdall_c_compiler_name
          MATCHES "^ccache")
        set(CMAKE_C_COMPILER_LAUNCHER "${_freya_ccache_launcher}")
      endif ()
      if (NOT CMAKE_CXX_COMPILER_LAUNCHER AND NOT _heimdall_cxx_compiler_name
          MATCHES "^ccache")
        set(CMAKE_CXX_COMPILER_LAUNCHER "${_freya_ccache_launcher}")
      endif ()
    else ()
      message(STATUS "ccache not found; compiling without cache")
    endif ()
endif ()

find_package(Vulkan REQUIRED)

set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "Disable assimp tests build")
set(SDL_TEST OFF CACHE BOOL "Disable SDL2 tests build")
set(SDL_X11_XTEST OFF CACHE BOOL "Disable SDL3 xtests build")
set(SDL_TEST_LIBRARY OFF CACHE BOOL "Disable SDL3 tests build")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "Build Shared Library")
set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL
        "Disable assimp warnings as errors")

include(FetchContent)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
# freya_make_available(): -O2 -g0 for dependencies in Debug builds.
include(FreyaDependencies)

FetchContent_Declare(
        SDL
        GIT_REPOSITORY "https://github.com/libsdl-org/SDL.git"
        GIT_TAG "release-3.4.16"
        GIT_SHALLOW TRUE
)
freya_make_available(SDL)

FetchContent_Declare(
        glm
        GIT_REPOSITORY "https://github.com/g-truc/glm.git"
        GIT_TAG "1.0.3"
        GIT_SHALLOW TRUE
)
freya_make_available(glm)

FetchContent_Declare(
        assimp
        GIT_REPOSITORY "https://github.com/assimp/assimp.git"
        GIT_TAG "v6.0.5"
        GIT_SHALLOW TRUE
)
freya_make_available(assimp)

FetchContent_Declare(
        skirnir
        GIT_REPOSITORY "https://github.com/gilmar-sales/Skirnir.git"
        GIT_TAG "v0.25.0"
        GIT_SHALLOW TRUE
)
freya_make_available(skirnir)

set(MESHOPT_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(MESHOPT_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
        meshoptimizer
        GIT_REPOSITORY "https://github.com/zeux/meshoptimizer.git"
        GIT_TAG "v0.25"
        GIT_SHALLOW TRUE
)
freya_make_available(meshoptimizer)

FetchContent_Declare(
        vma
        GIT_REPOSITORY "https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator.git"
        GIT_TAG "v3.4.0"
        GIT_SHALLOW TRUE
)
freya_make_available(vma)

# Runtime GLSL → SPIR-V compiler (fra::ShaderCompiler, shader hot reload).
# When OFF the API stays available but every compile reports an error.
option(FREYA_ENABLE_SHADER_COMPILER
        "Build shaderc for runtime shader compilation and hot reload" ON)
if (FREYA_ENABLE_SHADER_COMPILER)
    include(FetchShaderc)
endif ()

if (${CMAKE_CURRENT_SOURCE_DIR} STREQUAL ${CMAKE_SOURCE_DIR})
    option(FREYA_BUILD_EXAMPLES "Build Freya examples" ON)
    option(FREYA_BUILD_TESTS "Build Freya unit tests" ON)
else ()
    option(FREYA_BUILD_EXAMPLES "Build Freya examples" OFF)
    option(FREYA_BUILD_TESTS "Build Freya unit tests" OFF)
endif ()


file(GLOB_RECURSE Freya_SRCS CONFIGURE_DEPENDS src/**.cpp)

add_library(Freya ${Freya_SRCS}
        src/Freya/WindowOptions.cpp)

add_library(Freya::Freya ALIAS Freya)

target_compile_features(Freya PUBLIC cxx_std_26)
target_include_directories(Freya
        PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/vendor>
        PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Freya
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Freya/Core
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Freya/Builders
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Freya/Asset
        # Same-directory style includes in .cpp ("Renderer.hpp")
        ${CMAKE_CURRENT_SOURCE_DIR}/include/Freya
        ${CMAKE_CURRENT_SOURCE_DIR}/include/Freya/Core
        ${CMAKE_CURRENT_SOURCE_DIR}/include/Freya/Builders
        ${CMAKE_CURRENT_SOURCE_DIR}/include/Freya/Asset
        ${CMAKE_CURRENT_SOURCE_DIR}/include/Freya/Events
        ${Vulkan_INCLUDE_DIRS}
        ${vma_SOURCE_DIR}/include
)
target_link_libraries(Freya
        PUBLIC
        glm skirnir::skirnir
        PRIVATE
        SDL3::SDL3 assimp meshoptimizer ${Vulkan_LIBRARIES})

if (FREYA_ENABLE_SHADER_COMPILER)
    target_link_libraries(Freya PRIVATE shaderc)
    target_compile_definitions(Freya PRIVATE FREYA_HAS_SHADERC=1)
endif ()

# Intel XeSS (optional). The SDK is not vendored: point this at an unpacked
# XeSS SDK (the folder with inc/ and bin/). Headers are compiled against; the
# runtime loads libxess.dll from the executable's directory.
set(FREYA_XESS_SDK_DIR "" CACHE PATH
        "Unpacked Intel XeSS SDK (contains inc/xess). Empty disables XeSS.")
if (FREYA_XESS_SDK_DIR AND EXISTS "${FREYA_XESS_SDK_DIR}/inc/xess/xess_vk.h")
    target_include_directories(Freya PRIVATE "${FREYA_XESS_SDK_DIR}/inc")
    target_compile_definitions(Freya PRIVATE FREYA_HAS_XESS=1)
    message(STATUS "Freya: XeSS enabled (${FREYA_XESS_SDK_DIR})")
else ()
    target_compile_definitions(Freya PRIVATE FREYA_HAS_XESS=0)
endif ()

target_precompile_headers(Freya PRIVATE
        <memory>
        <limits>
        <cstdint>
        <string>
        <vector>
        <set>
        <iostream>
        <fstream>
        <vulkan/vulkan.hpp>
        <vulkan/vulkan_enums.hpp>
        <SDL3/SDL.h>
        <SDL3/SDL_events.h>
        <SDL3/SDL_vulkan.h>
        <Skirnir/Skirnir.hpp>
        ${CMAKE_CURRENT_SOURCE_DIR}/src/Freya/Pch.hpp
)

# ---------------------------------------------------------------------------
# Shader compilation pipeline
# ---------------------------------------------------------------------------
include(CompileShaders)

find_glslc()
add_shader_target(TARGET Shaders
        FROM "${CMAKE_CURRENT_SOURCE_DIR}/Shaders"
        INTO "${CMAKE_BINARY_DIR}/Resources/Shaders"
)
add_dependencies(Freya Shaders)

if (FREYA_BUILD_EXAMPLES)
    add_subdirectory(Examples)
endif (FREYA_BUILD_EXAMPLES)

if (FREYA_BUILD_TESTS)
    enable_testing()
    include(CTest)
    add_subdirectory(tests)
endif ()

option(FREYA_BUILD_BENCHMARKS "Build Freya benchmarks" OFF)

if (FREYA_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif ()
