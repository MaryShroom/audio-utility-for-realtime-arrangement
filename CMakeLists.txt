cmake_minimum_required(VERSION 3.16)
project(AURA VERSION 0.1.0 LANGUAGES CXX)

set(AURA_VERSION_STR "${PROJECT_VERSION}")
find_package(Git QUIET)

if(GIT_FOUND AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/.git")
    # Check if HEAD is directly on a tag
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --exact-match --tags HEAD
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        OUTPUT_VARIABLE AURA_EXACT_TAG
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )

    if(NOT AURA_EXACT_TAG STREQUAL "")
        string(REGEX REPLACE "^v" "" AURA_VERSION_STR "${AURA_EXACT_TAG}")
    else()
        # Count commits since the most recent tag; fall back to total commits if untagged
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --abbrev=0
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE AURA_LAST_TAG
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )

        if(NOT AURA_LAST_TAG STREQUAL "")
            set(AURA_COUNT_RANGE "${AURA_LAST_TAG}..HEAD")
        else()
            set(AURA_COUNT_RANGE "HEAD")
        endif()

        execute_process(
            COMMAND "${GIT_EXECUTABLE}" rev-list --count "${AURA_COUNT_RANGE}"
            WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            OUTPUT_VARIABLE AURA_DEV_COUNT
            OUTPUT_STRIP_TRAILING_WHITESPACE
            ERROR_QUIET
        )

        if(AURA_DEV_COUNT MATCHES "^[0-9]+$")
            set(AURA_VERSION_STR "${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}.${PROJECT_VERSION_PATCH}-dev.${AURA_DEV_COUNT}")
        endif()
    endif()
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(AURA_ENABLE_NATIVE "Enable -march=native for local benchmarking" OFF)
option(AURA_ENABLE_AVX2 "Enable -mavx2 -mfma for AVX2/FMA CPUs" OFF)
option(AURA_ENABLE_SSE42 "Enable -msse4.2 baseline vectorization" OFF)
option(AURA_ENABLE_UI "Build SDL2/OpenGL 3.3 Core UI" OFF)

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
    src/DrWavImpl.cpp
    src/AudioClipData.cpp
    src/Transport.cpp
    src/AudioTrack.cpp
    src/Mixer.cpp
    src/AutomationTarget.cpp
    src/AutomationRecorder.cpp
    src/MidiTrack.cpp
    src/MidiInput.cpp
    src/MidiPorts.cpp
    src/AudioCapture.cpp
    src/AudioDevices.cpp
    src/ProgramCapture.cpp
    src/RecordSession.cpp
    src/Json.cpp
    src/OfflineRenderer.cpp
    src/ProjectSerializer.cpp
    src/ProjectIO.cpp
    src/AudioLoader.cpp
    src/LatencyCompensator.cpp
    src/UndoStack.cpp
    src/ClapHost.cpp
    src/FxChain.cpp
    src/ClapScanner.cpp
    src/effects/ClapEffect.cpp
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

target_compile_definitions(aura PRIVATE AURA_VERSION_STR="${AURA_VERSION_STR}")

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

    target_sources(aura PRIVATE
        src/ui/MixerWidget.cpp
        src/ui/BottomPanel.cpp
        src/ui/SidePanel.cpp
        src/ui/BrowserWidget.cpp
        src/ui/InspectorWidget.cpp
        src/ui/FxPanelWidget.cpp
        src/ui/ProjectDialog.cpp
        src/ui/ProjectController.cpp
        src/ui/RenderController.cpp
        src/ui/PianoRollWidget.cpp
        src/ui/QuadBatch.cpp
        src/ui/TimelineWidget.cpp
        src/ui/TransportIndicator.cpp
        src/ui/FontAtlas.cpp
        src/ui/Icons.cpp
        src/ui/IconAtlas.cpp
        src/ui/UiRenderer.cpp
        src/ui/UiWindow.cpp
        src/ui/UiAudioCallback.cpp
        src/ui/OsWindow.cpp
        src/ui/PluginWindow.cpp
        src/ui/DetachedMixer.cpp
        src/ui/AppSettings.cpp
        src/ui/SettingsDropdown.cpp
        src/ui/PopupMenu.cpp
        src/ui/OsPopupMenu.cpp
        src/ui/Toast.cpp
    )
    target_link_libraries(aura PRIVATE SDL2::SDL2 OpenGL::GL)
    target_compile_definitions(aura PRIVATE AURA_HAS_UI=1)
endif()

