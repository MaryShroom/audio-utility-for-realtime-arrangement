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

## Build and Run Project
### Normal Debug Build

User Interface Mode

``` bash
cmake -B build-debug -G Ninja -DCMAKE_BUILD_TYPE=Debug -DAURA_ENABLE_UI=ON
cmake --build build-debug
./build-debug/aura
```

Headless Mode

``` bash
cmake -B build-debug-headless -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build-debug-headless
./build-debug-headless/aura
```

### Debug with AddressSanitizer + UndefinedBehaviorSanitizer Build

Use flag `-DAURA_ENABLE_UI=ON` to enable UI. Required `libsdl2-dev` / `libgl-dev`.

#### User Interface Mode

``` bash
cmake -B build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined" \
  -DAURA_ENABLE_UI=ON
cmake --build build-asan
./build-asan/aura
```

#### Headless Mode

``` bash
cmake -B build-asan-headless -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build-asan-headless
./build-asan-headless/aura
```

### Debug with ThreadSanitizer Build (UI)

#### User Interface Mode

``` bash
cmake -B build-tsan -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread" \
  -DAURA_ENABLE_UI=ON
cmake --build build-tsan
./build-tsan/aura
```

#### Headless Mode

``` bash
cmake -B build-tsan-headless -G Ninja \
  -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan-headless
./build-tsan-headless/aura
```

If there are warnings about PulseAudio complaining before even running, add suppress external PulseAudio and Mesa/Gallium races in TSan

``` bash
cat << 'EOF' > ./build-tsan/tsan.supp
race:libpulsecommon
race:libpulse
race:libgallium
race:libGLX_mesa
EOF
# Or for headless mode build
cat << 'EOF' > ./build-tsan-headless/tsan.supp
race:libpulsecommon
race:libpulse
race:libgallium
race:libGLX_mesa
EOF

# And run with TSAN_OPTIONS
TSAN_OPTIONS="suppressions=tsan.supp" setarch x86_64 -R ./build-tsan/aura

# Or run with TSAN_OPTIONS in headless mode
TSAN_OPTIONS="suppressions=tsan.supp" setarch x86_64 -R ./build-tsan-headless/aura
```

### Release Build

Use flag `-DAURA_ENABLE_UI=ON` to enable UI. Required `libsdl2-dev` / `libgl-dev`.

#### Default (portable baseline)

Mid-2000s 64-bit CPUs (e.g., AMD K8 / Opteron/Athlon 64, Intel Core 2 / early Xeon)

``` bash
cmake -B build-release -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DAURA_ENABLE_UI=ON
cmake --build build-release
./build-release/aura
```

#### SSE4.2 option

Intel Nehalem (1st-gen Core i3/i5/i7, ~2008) / AMD Bulldozer (~2011)

``` bash
cmake -B build-sse42 -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DAURA_ENABLE_UI=ON \
  -DAURA_ENABLE_SSE42=ON
cmake --build build-sse42
./build-sse42/aura
```

#### AVX2 + FMA option

Intel Haswell (4th-gen Core, ~2013) / AMD Excavator (~2015) or Ryzen (1st-gen Zen, 2017)

``` bash
cmake -B build-avx2 -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DAURA_ENABLE_UI=ON \
  -DAURA_ENABLE_AVX2=ON
cmake --build build-avx2
./build-avx2/aura
```

#### Native local tuning

Whatever CPU is compiling the binary

``` bash
cmake -B build-native -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DAURA_ENABLE_UI=ON \
  -DAURA_ENABLE_NATIVE=ON
cmake --build build-native
./build-native/aura
```
