# Build the driver from source

The driver is built with CMake 3.16 or later and a C++20 compiler. [JerryScript](https://jerryscript.net/) (the JavaScript engine, built into the driver), [spdlog](https://github.com/gabime/spdlog), [nlohmann/json](https://github.com/nlohmann/json) and the VSCP headers are fetched by CMake (`FetchContent`), each at a fixed version: no other library is needed, on any system. pandoc makes the man page (Linux, macOS); without it the man page is skipped.

The JavaScript heap of each driver instance is 1 MB; set another size (in KB) with `-DDM_JS_HEAP_KB=4096`.

## Linux and the Raspberry Pi

```bash
sudo apt install build-essential cmake git pandoc
git clone https://github.com/grodansparadis/vscpl2drv-dm.git
cd vscpl2drv-dm
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build
sudo cmake --install build
```

`./build-unix.sh` does the same as a debug build. Packages: `cd build && cpack -G DEB` (or `TGZ`).

### Cross-compiling for the Raspberry Pi

On a Debian bookworm PC (the base of Raspberry Pi OS 12), for 64-bit Raspberry Pi OS (arm64):

```bash
sudo apt install cmake pandoc g++-aarch64-linux-gnu
cmake -S . -B build-arm64 -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
  -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
  -DCPACK_DEBIAN_PACKAGE_ARCHITECTURE=arm64
cmake --build build-arm64 --parallel
cpack --config build-arm64/CPackConfig.cmake -G DEB -B build-arm64/packages
```

For 32-bit Raspberry Pi OS (armhf) use `g++-arm-linux-gnueabihf`, `arm-linux-gnueabihf` and `CMAKE_SYSTEM_PROCESSOR=armv7l`. The tests run on the PC with QEMU (`qemu-user-static`): `qemu-aarch64-static -L /usr/aarch64-linux-gnu build-arm64/test-dm build-arm64/libvscpl2drv-dm.so build-arm64/test-action.so` (and `build-arm64/test-dmcore`). The CI builds both this way.

## Windows

With Visual Studio 2022 (the "Desktop development with C++" workload) and CMake:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release
cd build && cpack -G ZIP -C Release
```

## macOS

With the Xcode command line tools (`xcode-select --install`) and CMake (`brew install cmake`):

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"
cmake --build build --parallel
ctest --test-dir build
```

## The tests

The build makes two test programs and a test library:

* *test-dmcore* checks the decision matrix on its own: each kind of condition (class and type ranges, priority, head bits, GUID with a mask, obid, size, data bytes with masks and comparisons, measurements with values and hysteresis, time windows), `min-interval` and `stop`, the event strings and JSON, the fields, bad rows, the script engine (state, `vscp.send`, `vscp.enableRow`, a script that runs too long, an exception, a syntax error) and the program runner (arguments, environment, a time-out, a missing program). It also measures how fast the matching is.
* *test-dm* loads the driver through the Level II driver API and runs every action: `send-event` (fields, JSON, `{{event}}`), `log`, `program`, `library` (with *test-action*, a library made for the test), stored and inline scripts, the HLO commands, a reload with a new row and one with an error, and refused configurations. It measures how fast events are taken and how long it is from an event in to the event a row sends.

```bash
build/test-dmcore
build/test-dm build/libvscpl2drv-dm.so build/test-action.so
```

They take a few seconds.

[filename](./bottom-copyright.md ':include')
