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

### Debug with AddressSanitizer + UndefinedBehaviorSanitizer Build

``` bash
cmake -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-asan
```

### Debug with ThreadSanitizer Build

``` bash
cmake -B build-tsan -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan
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

# Debug with AddressSanitizer + UndefinedBehaviorSanitizer Build
./build-asan/aura

# Debug with ThreadSanitizer Build
./build-tsan/aura

# If there are warnings about PulseAudio complaining before even running, add suppress external PulseAudio races in TSan
cat << 'EOF' > ./build-tsan/tsan.supp
race:libpulsecommon
race:libpulse
EOF
# And run with TSAN_OPTIONS
TSAN_OPTIONS="suppressions=tsan.supp" setarch x86_64 -R ./build-tsan/aura

# Release Build
./build_release/aura
```
