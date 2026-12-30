# RTTV
NBTV

## Requirements

- CMake 3.16 or newer, `make` and git
- A C++23 compiler with `std::expected` (GCC 12 or newer)
- GLFW 3 and OpenGL
- `ffmpeg` with AV1 (`libaom-av1` and `libdav1d`), only to send and receive videos

On Ubuntu/Debian:

```bash
sudo apt install build-essential cmake git libglfw3-dev libgl-dev ffmpeg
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

Videos and animated GIFs work in the same way (`./build/rttv video.mp4`). They are sent in AV1,
in 160 x 120 without their sound, with 10 pictures per second (5 or 2 when the link is slow). The quality follows the speed
of the link: use the highest modulation that works. After a lost packet, the picture can stop
for a few seconds, so keep the error correction on.

To send an image or a video with sound:

1. RX: choose the microphone and press **Listen**, on the same computer or on another one.
2. TX: choose the speaker and press **Send**.

**Waveform** chooses how the data becomes a sound:

| Choice | Sound | Speed (LDPC 3/4) | Use it when |
| --- | --- | --- | --- |
| OFDM | 3 kHz wide, where you want | 2.6 (QPSK) to 16 kbit/s (4096-QAM) | You use a speaker and a microphone, or a radio |
| Single carrier | 2.5 to 17.5 kHz | 15 (QPSK) to 50 kbit/s (4096-QAM) | You use a cable |

The OFDM settings are at the top of the window. TX and RX **must use the same values**, RX cannot
guess them:

- **Center**: middle of the signal. Small speakers are weak below 1 kHz. A voice radio needs about 1500 Hz.
- **Carriers**: more carriers are faster, but use more bandwidth.
- **Pilots**: known values, used to follow the speed of the sound cards. Fewer pilots are a bit faster.
- **Spacing**: between two carriers. 3 Hz is good in a room. 1.5 Hz accepts even longer echoes, but
  only with a center below about 5 kHz. 23 or 47 Hz is better for a radio, or when something moves.

OFDM sends the packets in blocks of about 4 seconds (8 with 1.5 Hz), mixed together: a short noise damages
all of them a little, and the error correction repairs them. So RX shows nothing before the end of the first
block, and a video is about 11 seconds late. Always use an error correction with 256-QAM and above.

When the image does not arrive, look at the **Channel** tab of RX: it shows the signal and the noise received
on each carrier. Move the center to where the signal is the highest above the noise. In a room, start with
16-QAM and LDPC 1/2, then try 64-QAM. If nothing arrives, try QPSK.

**Compression** makes the image much faster to send. Each packet can be decoded alone, so a lost
packet is only a small hole, filled the next time the image is sent with **Repeat**. Choose
**None** to receive exactly the same pixels.

**Error correction** repairs the bits damaged by the noise, but sends fewer bits of the image:

| Choice | Use it when |
| --- | --- |
| None | The signal is very clean (cable) |
| LDPC 8/9 or 4/5 | The signal is good, and you want more speed |
| Convolutional 3/4 | Same speed as LDPC 3/4, repairs a bit less |
| LDPC 3/4 or 2/3 | Most of the time |
| LDPC 1/2 | There is a lot of noise. Slower |
| LDPC 2/5 or 1/4 | Almost nothing arrives with the others. Very slow, best with OFDM and QPSK |

LDPC 3/4 means that 3 bits out of 4 are data. The other ones are there to repair the errors.

**LDPC type** changes how much noise the same LDPC can repair, at the same speed:

| Choice | Use it when |
| --- | --- |
| Regular | To compare: every bit is in 3 checks |
| Irregular | Most of the time. Some bits are in more checks, and help to repair the others |
| Irregular, 4 packets | Nothing moves. Longer blocks repair a bit more noise, but 4 packets are lost together. Only with OFDM |

With OFDM, RX decodes a damaged block a second time. The repaired packets, the headers and the pilots
show exactly what the room did to the sound, so RX measures it again and tries the other packets again. This helps
the most when something moves slowly. RX shows how many packets were saved.

RX finds the modulation and the other settings by itself. **Save** writes the received image as
a PNG file. Nothing is played or recorded before
you press these buttons.

Start with QPSK and a cable between the output and the input. Turn off the noise reduction and
the echo cancellation of the microphone in the system settings: they damage the signal.

## Performance graph

A second small program shows how good the error correction is:

```sh
./build/rttv_performance
```

It sends random packets through each code, adds noise, and counts what is left:

- **BER** (bit error rate): part of the bits that are wrong.
- **FER** (frame error rate): part of the packets that are lost. One wrong bit is enough to lose a packet.
- **Eb/N0**: energy of each bit of data / noise, in dB. More to the right = less noise. A strong code
  sends more bits, so each one has less energy: the comparison is fair.
- **Dashed lines**: Shannon limit with this QAM. A perfect code with very long blocks would work just to the right of it.

The closer a curve is to its dashed line, the better the code. You can compare the error corrections,
the LDPC types or the modulations. **Save CSV** writes the numbers in `performance.csv`, in the current folder.

Points with fewer than 5 lost packets are not drawn: they are only luck. With a slower precision, rarer
errors can be seen.

**Very low rates (CV-QKD)** is there for fun: LDPC codes that send 50 or 100 bits for each bit of data, and
still work when the noise is 60 times stronger than the signal. They come from
[this paper](https://arxiv.org/abs/2107.06242) about quantum key distribution. They are not in the app: one block
of 1 000 000 bits would take minutes to send by sound. A lost packet is a whole block here, so the measure is slow.

Only the coding is measured, with pure noise. A real room also has echoes and movement.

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
