# RTTV
NBTV

## Requirements

- CMake 3.16 or newer, `make` and git
- A C++23 compiler with `std::expected` (GCC 12 or newer)
- GLFW 3 and OpenGL

On Ubuntu/Debian:

```bash
sudo apt install build-essential cmake git libglfw3-dev libgl-dev
```

Dear ImGui is downloaded automatically the first time you configure.

## Build

Run all commands from the project root. Configure once first:

```bash
cmake -B build
```

Builds are optimized (`Release`) by default. To use a debugger, configure with
`cmake -B build -DCMAKE_BUILD_TYPE=Debug` instead.

Then build what you need:

| What | Command |
| --- | --- |
| Everything (app and tests) | `cmake --build build -j 8` |
| Only the app | `cmake --build build -j 8 --target rttv` |
| Only the tests | `cmake --build build -j 8 --target tests` |
| One test | `cmake --build build -j 8 --target test_signal_frame` |

## Run the app

```bash
./build/rttv
```

It starts with a test image. To send your own, press **Open**, drop a file on the window, type
its path, or give it when you start the app:

```bash
./build/rttv photo.jpg
```

To send an image with sound:

1. RX: choose the microphone and press **Listen**, on the same computer or on another one.
2. TX: choose the speaker and press **Send**.

**Compression** makes the image much faster to send. Each packet can be decoded alone, so a lost
packet is only a small hole, filled the next time the image is sent with **Repeat**. Choose
**None** to receive exactly the same pixels.

**Error correction** repairs the bits damaged by the noise, but sends fewer bits of the image:

| Choice | Use it when |
| --- | --- |
| None | The signal is very clean (cable) |
| Convolutional 3/4 | Same speed as LDPC 3/4, repairs a bit less |
| LDPC 3/4 | Most of the time |
| LDPC 1/2 | There is a lot of noise. Slower |

RX finds the modulation and the other settings by itself. **Save** writes the received image as
a PNG file. Nothing is played or recorded before
you press these buttons.

Start with QPSK and a cable between the output and the input. Turn off the noise reduction and
the echo cancellation of the microphone in the system settings: they damage the signal.

## Run the tests

| What | Command |
| --- | --- |
| All tests | `ctest --test-dir build --output-on-failure` |
| One test | `ctest --test-dir build --output-on-failure -R '^test_signal_frame$'` |
| All tests in `test/signal/` | `ctest --test-dir build --output-on-failure -R '^test_signal_'` |
| List the tests | `ctest --test-dir build -N` |

`ctest --test-dir` needs CMake 3.20 or newer. With an older version, run `ctest` from inside `build/`.

You can also run a test directly:

```bash
./build/test_signal_frame
```

## Add code or tests

New `.cpp` files are found automatically, with no change to `CMakeLists.txt`.

- **Code:** put `.cpp` files in `src/` and headers in `inc/`.
- **Tests:** put a `.cpp` file with its own `main()` in `test/`. Return 0 if it passes and anything else if it fails.

Tests are named after their path: `test/signal/frame.cpp` becomes `test_signal_frame`.
