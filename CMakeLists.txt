cmake_minimum_required(VERSION 3.25)

project(Cubestead
    VERSION 0.1.0
    DESCRIPTION "Cubestead - a single-player voxel sandbox"
    LANGUAGES CXX)

# -----------------------------------------------------------------------------
# Options
# -----------------------------------------------------------------------------
# The graphical executable links raylib, which on Linux needs OpenGL/X11
# development libraries. Headless machines (CI, containers without a display)
# can configure with -DCUBESTEAD_BUILD_APP=OFF to build and test only the
# platform-independent engine code.
option(CUBESTEAD_BUILD_APP "Build the graphical Cubestead executable" ON)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# -----------------------------------------------------------------------------
# Helpers
# -----------------------------------------------------------------------------
function(cubestead_apply_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# -----------------------------------------------------------------------------
# Engine library (platform independent; window.cpp is added only for the app)
# -----------------------------------------------------------------------------
find_package(Threads REQUIRED)

add_library(cubestead_engine STATIC
    engine/free_camera.cpp
    engine/fps_counter.cpp
    engine/day_cycle.cpp
    engine/frustum.cpp
    engine/job_system.cpp
    engine/voxel_raycast.cpp)
add_library(cubestead::engine ALIAS cubestead_engine)

target_include_directories(cubestead_engine PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_compile_features(cubestead_engine PUBLIC cxx_std_20)
target_link_libraries(cubestead_engine PUBLIC Threads::Threads)
cubestead_apply_warnings(cubestead_engine)

# -----------------------------------------------------------------------------
# FastNoiseLite (single-header noise library, MIT - Jordan Peck / Auburn
# workspace; pinned to match the copy the heightmap tuning was done against)
# -----------------------------------------------------------------------------
include(FetchContent)
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()
FetchContent_Declare(fastnoiselite
    GIT_REPOSITORY https://github.com/Auburn/FastNoiseLite.git
    GIT_TAG v1.1.1
    GIT_SHALLOW TRUE)
FetchContent_Populate(fastnoiselite)

add_library(fastnoise_lite INTERFACE)
target_include_directories(fastnoise_lite INTERFACE
    "${fastnoiselite_SOURCE_DIR}/Cpp")
target_compile_features(fastnoise_lite INTERFACE cxx_std_20)

# -----------------------------------------------------------------------------
# Game library (platform independent: blocks, chunks, atlas, mesher)
# -----------------------------------------------------------------------------
add_library(cubestead_game STATIC
    game/editing.cpp
    game/lighting.cpp
    game/transparent_sort.cpp
    game/clouds.cpp
    game/particles.cpp
    game/ambient.cpp
    game/viewmodel.cpp
    game/mining.cpp
    game/weather.cpp
    game/mobs.cpp
    game/hotbar.cpp
    game/atlas.cpp
    game/chunk_mesher.cpp
    game/chunk_snapshot.cpp
    game/chunk_streamer.cpp
    game/player.cpp
    game/sample_chunk.cpp
    game/save.cpp
    game/world.cpp
    game/worldgen.cpp)
add_library(cubestead::game ALIAS cubestead_game)

target_include_directories(cubestead_game PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/game")
target_compile_features(cubestead_game PUBLIC cxx_std_20)
target_link_libraries(cubestead_game PUBLIC cubestead::engine fastnoise_lite)
cubestead_apply_warnings(cubestead_game)

# -----------------------------------------------------------------------------
# Dependencies (pinned, fetched at configure time)
# -----------------------------------------------------------------------------
include(FetchContent)

if(CUBESTEAD_BUILD_APP)
    # raylib 6.0 - the exact version the PRD pins. Examples/games off so a
    # clean clone only builds what Cubestead needs.
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_GAMES OFF CACHE BOOL "" FORCE)

    FetchContent_Declare(raylib
        GIT_REPOSITORY https://github.com/raysan5/raylib.git
        GIT_TAG 6.0
        GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(raylib)

    target_sources(cubestead_engine PRIVATE engine/window.cpp)
    target_link_libraries(cubestead_engine PUBLIC raylib)

    add_executable(cubestead_app
        game/main.cpp
        game/world_renderer.cpp
        game/sfx.cpp)
    set_target_properties(cubestead_app PROPERTIES OUTPUT_NAME "Cubestead")
    target_link_libraries(cubestead_app PRIVATE cubestead::engine cubestead::game)
    cubestead_apply_warnings(cubestead_app)
endif()

# -----------------------------------------------------------------------------
# Tests (doctest, header-only for our purposes)
# -----------------------------------------------------------------------------
include(CTest)
if(BUILD_TESTING)
    # Populate (download) only: running doctest's own CMakeLists would fail on
    # CMake >= 4 because its cmake_minimum_required predates that release.
    # We only need the single header, so expose it as an INTERFACE target.
    FetchContent_Declare(cubestead_doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG v2.4.12
        GIT_SHALLOW TRUE)
    # FetchContent_Populate is deprecated from CMake 3.30 (policy CMP0169);
    # opt back into the old behaviour just for this call so builds stay
    # warning-free on new CMake and still work on CMake 3.25-3.29.
    if(POLICY CMP0169)
        cmake_policy(SET CMP0169 OLD)
    endif()
    FetchContent_Populate(cubestead_doctest)

    add_library(doctest INTERFACE)
    add_library(doctest::doctest ALIAS doctest)
    target_include_directories(doctest INTERFACE "${cubestead_doctest_SOURCE_DIR}")
    target_compile_features(doctest INTERFACE cxx_std_20)

    add_executable(cubestead_tests
        tests/m0_tests.cpp
        tests/m1_tests.cpp
        tests/m2_tests.cpp
        tests/m3_tests.cpp
    tests/m4_tests.cpp
    tests/m5_tests.cpp
    tests/m6_tests.cpp
    tests/p2_tests.cpp)
    target_link_libraries(cubestead_tests PRIVATE
        cubestead::engine cubestead::game doctest::doctest)
    cubestead_apply_warnings(cubestead_tests)

    add_test(NAME cubestead_tests COMMAND cubestead_tests)
endif()
