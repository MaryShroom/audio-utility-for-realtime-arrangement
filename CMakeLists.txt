cmake_minimum_required(VERSION 3.16)
project(AURA VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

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
    src/effects/OnePoleFilter.cpp
    src/effects/StereoDelay.cpp
)

add_executable(aura
    src/main.cpp
    ${AURA_ENGINE_SOURCES}
)

target_include_directories(aura
    PRIVATE
        include
    SYSTEM PRIVATE
        third_party
)
target_link_libraries(aura PRIVATE
    ALSA::ALSA
    Threads::Threads
)
target_compile_options(aura PRIVATE -Wall -Wextra -Wpedantic)

add_executable(aura_test
    src/test_file.cpp
    ${AURA_ENGINE_SOURCES}
)

target_include_directories(aura_test
    PRIVATE
        include
    SYSTEM PRIVATE
        third_party
)
target_link_libraries(aura_test PRIVATE
    ALSA::ALSA
    Threads::Threads
)
target_compile_options(aura_test PRIVATE -Wall -Wextra -Wpedantic)
