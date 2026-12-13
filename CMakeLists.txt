cmake_minimum_required(VERSION 3.16)
project(AURA VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AURA_ENABLE_NATIVE "Enable -march=native for local benchmarking" OFF)
option(AURA_ENABLE_AVX2 "Enable -mavx2 -mfma for AVX2/FMA CPUs" OFF)
option(AURA_ENABLE_SSE42 "Enable -msse4.2 baseline vectorization" OFF)
option(AURA_ENABLE_UI "Build SDL2/OpenGL UI skeleton" OFF)

add_library(aura_simd_options INTERFACE)
if(AURA_ENABLE_NATIVE)
    target_compile_options(aura_simd_options INTERFACE -march=native)
elseif(AURA_ENABLE_AVX2)
    target_compile_options(aura_simd_options INTERFACE -mavx2 -mfma)
elseif(AURA_ENABLE_SSE42)
    target_compile_options(aura_simd_options INTERFACE -msse4.2)
endif()

find_package(ALSA REQUIRED)
find_package(Threads REQUIRED)

set(AURA_ENGINE_SOURCES
    src/AlsaOutput.cpp
    src/AudioEngine.cpp
    src/Oscillator.cpp
    src/DrWavImpl.cpp
    src/AudioClipData.cpp
    src/Transport.cpp
    src/AudioTrack.cpp
    src/Mixer.cpp
    src/MidiInput.cpp
    src/AudioCapture.cpp
    src/Json.cpp
    src/OfflineRenderer.cpp
    src/ProjectSerializer.cpp
    src/LatencyCompensator.cpp
    src/UndoStack.cpp
    src/ClapHost.cpp
    src/effects/OnePoleFilter.cpp
    src/effects/StereoDelay.cpp
)

set(AURA_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

set(AURA_SYSTEM_INCLUDE_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/clap/include
)

set(AURA_LIBS
    ALSA::ALSA
    Threads::Threads
    ${CMAKE_DL_LIBS}
)

if(AURA_ENABLE_UI)
    add_executable(aura
        src/UiMain.cpp
        ${AURA_ENGINE_SOURCES}
    )
else()
    add_executable(aura
        src/Main.cpp
        ${AURA_ENGINE_SOURCES}
    )
endif()

target_include_directories(aura
    PRIVATE
        ${AURA_INCLUDE_DIRS}
    SYSTEM PRIVATE
        ${AURA_SYSTEM_INCLUDE_DIRS}
)
target_link_libraries(aura PRIVATE ${AURA_LIBS} aura_simd_options)
target_compile_options(aura PRIVATE -Wall -Wextra -Wpedantic)

if(AURA_ENABLE_UI)
    find_package(SDL2 REQUIRED)
    find_package(OpenGL REQUIRED)

    # Dear ImGui is downloaded automatically the first time you configure.
    include(FetchContent)
    FetchContent_Declare(imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG v1.91.5)
    FetchContent_MakeAvailable(imgui)

    target_sources(aura PRIVATE
        src/ui/MixerWidget.cpp
        src/ui/QuadBatch.cpp
        src/ui/TimelineWidget.cpp
        src/ui/TransportIndicator.cpp
        src/ui/FontAtlas.cpp
        src/ui/Icons.cpp
        src/ui/UiRenderer.cpp
        src/ui/UiWindow.cpp
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    )
    target_include_directories(aura SYSTEM PRIVATE
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
    )
    target_link_libraries(aura PRIVATE SDL2::SDL2 OpenGL::GL)
    target_compile_definitions(aura PRIVATE AURA_HAS_UI=1)
endif()

add_executable(aura_test
    src/test_file.cpp
    ${AURA_ENGINE_SOURCES}
)

target_include_directories(aura_test
    PRIVATE
        ${AURA_INCLUDE_DIRS}
    SYSTEM PRIVATE
        ${AURA_SYSTEM_INCLUDE_DIRS}
)
target_link_libraries(aura_test PRIVATE ${AURA_LIBS} aura_simd_options)
target_compile_options(aura_test PRIVATE -Wall -Wextra -Wpedantic)
