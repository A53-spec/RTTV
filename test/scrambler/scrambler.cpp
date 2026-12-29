#include "scrambler/scrambler.hpp"
#include <cstdio>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define CHECK_INVALID(expr) \
    do { \
        bool threw = false; \
        try { (void)(expr); } catch (const std::invalid_argument&) { threw = true; } \
        if (!threw) { std::printf("FAIL line %d: %s did not throw\n", __LINE__, #expr); failures++; } \
    } while (0)

using Bytes = std::vector<uint8_t>;
using Bits = std::vector<bool>;
using Taps = std::vector<std::size_t>;

int main() {
    // This LFSR repeats 000100110101111 (see the LFSR test). Bits go into each
    // byte from bit 0 to bit 7, so the scrambling bytes are C8 7A 64 3D ...
    const Taps taps = {2, 3};
    const Bits seed = {1, 0, 0, 0};
    const Frame zeros(2);
    const Frame first(Bytes{0xC8, 0x7A});
    const Frame second(Bytes{0x64, 0x3D});

    // Zeros give the scrambling bytes, other data is XORed with them
    Scrambler s(taps, seed);
    const Frame data(Bytes{0xFF, 0x0F});
    const Frame scrambled(Bytes{0x37, 0x75});
    CHECK(s.frame_scramble(zeros) == first);
    CHECK(s.frame_scramble(data) == scrambled);
    CHECK(s.frame_descramble(scrambled) == data);
    CHECK(data == Frame(Bytes{0xFF, 0x0F})); // the input is not modified

    // By default every frame restarts the sequence
    CHECK(s.scramble({zeros, zeros}) == Frames({first, first}));

    // Without reset, the sequence continues from one frame to the next, and between calls
    Scrambler continuous(taps, seed, false);
    CHECK(continuous.scramble({zeros, zeros}) == Frames({first, second}));
    Scrambler two_calls(taps, seed, false);
    CHECK(two_calls.frame_scramble(zeros) == first);
    CHECK(two_calls.frame_scramble(Frame()) == Frame()); // uses no bits
    CHECK(two_calls.frame_scramble(zeros) == second);

    // Nothing to scramble
    CHECK(s.scramble({}).empty());
    CHECK(s.descramble({}).empty());

    // Random frames of different sizes come back, in both modes
    const Taps dvb_taps = {13, 14};
    const Bits dvb_seed = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    Frames frames;
    for (std::size_t size : {100, 0, 1, 188}) {
        frames.push_back(Frame(size));
        frames.back().fill_random();
    }

    for (bool reset : {true, false}) {
        Scrambler tx(dvb_taps, dvb_seed, reset);
        Scrambler rx(dvb_taps, dvb_seed, reset);
        const Frames sent = tx.scramble(frames);
        CHECK(sent != frames);
        CHECK(rx.descramble(sent) == frames);
    }

    // Losing the first frame: the next one is fine with reset, broken without
    for (bool reset : {true, false}) {
        Scrambler tx(taps, seed, reset);
        Scrambler rx(taps, seed, reset);
        const Frames sent = tx.scramble({data, data});
        CHECK((rx.frame_descramble(sent[1]) == data) == reset);
    }

    // Invalid taps or seed
    CHECK_INVALID(Scrambler(Taps{}, seed));
    CHECK_INVALID(Scrambler(Taps{4}, seed));
    CHECK_INVALID(Scrambler(taps, Bits{}));
    CHECK_INVALID(Scrambler(taps, Bits{0, 0, 0, 0}));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
