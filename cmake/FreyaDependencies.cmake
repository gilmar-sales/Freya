# FreyaDependencies.cmake
# ---------------------------------------------------------------------------
# freya_make_available(<name>...) — FetchContent_MakeAvailable wrapper that,
# in Debug builds, compiles the fetched sub-projects with -O2 -g0 instead of
# the Debug defaults.
#
# Why: third-party debug info dominates Debug link times and binary sizes
# (assimp alone is ~300 MB, glslang + SPIRV-Tools ~700 MB per executable),
# and unoptimized dependencies (assimp import, SPIRV-Tools, SDL) slow Debug
# runs down. Freya's own code, tests and examples keep full Debug flags.
#
# Header-only dependencies (glm, VMA, nlohmann_json) are unaffected: their
# code is instantiated inside Freya's translation units.
#
# The flags are set as directory-scope variables before add_subdirectory()
# runs, so each sub-project captures them, and are restored afterwards.
# Assertions are untouched (NDEBUG stays undefined).
#
# Options:
#   FREYA_OPTIMIZE_DEPENDENCIES   ON by default; OFF builds every dependency
#                                 with plain Debug flags.
#   FREYA_DEBUGGABLE_DEPENDENCIES FetchContent names that keep Debug flags,
#                                 e.g. -DFREYA_DEBUGGABLE_DEPENDENCIES=skirnir
#                                 to step into Skirnir.
# ---------------------------------------------------------------------------

include_guard(GLOBAL)
include(FetchContent)

option(FREYA_OPTIMIZE_DEPENDENCIES
        "Build third-party dependencies with -O2 -g0 in Debug builds" ON)
set(FREYA_DEBUGGABLE_DEPENDENCIES "" CACHE STRING
        "Dependencies (FetchContent names) that keep Debug flags")

# A macro, not a function: FetchContent_MakeAvailable defines <name>_SOURCE_DIR
# and friends in the caller's scope.
macro(freya_make_available)
    foreach (_freya_dep IN ITEMS ${ARGN})
        set(_freya_dep_optimize OFF)
        if (FREYA_OPTIMIZE_DEPENDENCIES AND
                CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
            set(_freya_dep_optimize ON)
            foreach (_freya_keep IN LISTS FREYA_DEBUGGABLE_DEPENDENCIES)
                string(TOLOWER "${_freya_keep}" _freya_keep)
                string(TOLOWER "${_freya_dep}" _freya_dep_lower)
                if (_freya_keep STREQUAL _freya_dep_lower)
                    set(_freya_dep_optimize OFF)
                endif ()
            endforeach ()
        endif ()

        if (_freya_dep_optimize)
            set(_freya_saved_c_flags_debug "${CMAKE_C_FLAGS_DEBUG}")
            set(_freya_saved_cxx_flags_debug "${CMAKE_CXX_FLAGS_DEBUG}")
            set(CMAKE_C_FLAGS_DEBUG "-O2 -g0")
            set(CMAKE_CXX_FLAGS_DEBUG "-O2 -g0")
        endif ()

        FetchContent_MakeAvailable(${_freya_dep})

        if (_freya_dep_optimize)
            set(CMAKE_C_FLAGS_DEBUG "${_freya_saved_c_flags_debug}")
            set(CMAKE_CXX_FLAGS_DEBUG "${_freya_saved_cxx_flags_debug}")
        endif ()
    endforeach ()
endmacro()
