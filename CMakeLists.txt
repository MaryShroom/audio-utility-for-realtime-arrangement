cmake_minimum_required(VERSION 3.16)
project(AURA VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(ALSA REQUIRED)
find_package(Threads REQUIRED)

add_executable(aura
    src/main.cpp
    src/AlsaOutput.cpp
    src/AudioEngine.cpp
    src/Oscillator.cpp
)

target_sources(aura PRIVATE
    src/DrWavImpl.cpp
    src/AudioClipData.cpp
    src/Transport.cpp
    src/AudioTrack.cpp
    src/Mixer.cpp
    src/MidiInput.cpp
    src/AudioCapture.cpp
    src/effects/OnePoleFilter.cpp
    src/effects/StereoDelay.cpp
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
