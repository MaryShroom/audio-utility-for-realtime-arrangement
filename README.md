# Audio Utility for Realtime Arrangement
A Digital Audio Workstation

## Development Tools
### Ubuntu 24.04

``` bash
sudo apt update
sudo apt install -y build-essential cmake ninja-build libasound2-dev alsa-utils gcc-14 g++-14

# Verify if installed
g++ --version
cmake --version
ninja --version
aplay -l   # lists ALSA playback devices
```

## Build Project
### Debug Build

``` bash
cmake -B build_debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build_debug
```

### Release Build

``` bash
cmake -B build_release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build_release
```

## Run Compiled Project

``` bash
# Debug Build
./build_debug/aura

# Release Build
./build_release/aura
```
