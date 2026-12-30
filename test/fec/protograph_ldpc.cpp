#include "fec/protograph_ldpc.hpp"
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static Frame random_frame(std::size_t size) {
    Frame frame(size);
    frame.fill_random();
    return frame;
}

// +1 or -1 is sent. noise: its power, for a signal of 1
static std::vector<float> receive(const Frame& coded, float noise) {
    static std::mt19937 rng(1);
    std::normal_distribution<float> random(0, std::sqrt(noise));
    std::vector<float> soft_bits(coded.getsize() * 8);
    for (std::size_t i = 0; i < soft_bits.size(); i++) {
        soft_bits[i] = 2 * ((coded.getbit(i / 8, i % 8) ? -1.0f : 1.0f) + random(rng)) / noise;
    }
    return soft_bits;
}

static void test_code(const Protograph& protograph, std::size_t rate, std::size_t copies, float noise) {
    const ProtographLDPC code(protograph, copies);
    CHECK(code.data_bits() == copies);
    CHECK(code.block_bits() == rate * copies);
    CHECK(code.short_loops() == 0);

    // Several blocks, the last one filled with zeros
    const std::size_t bytes = copies / 8;
    const Frame longer = random_frame(bytes * 2 + 10);
    const Frame coded = code.encode(longer);
    CHECK(coded.getsize() == 3 * bytes * rate);
    const Frame decoded = code.decode(receive(coded, 0.5f));
    CHECK(decoded.getsize() == 3 * bytes);
    CHECK(Frame(decoded.data(), longer.getsize()) == longer);

    // All the ways of being special: the data has an odd or even number of ones, and B[0] is the last bit
    Frame special(bytes);
    special.fill(0);
    CHECK(code.decode(receive(code.encode(special), 0.5f)) == special);
    special.setbit(0, 0, true);
    CHECK(code.decode(receive(code.encode(special), 0.5f)) == special);
    special.setbit(bytes - 1, 7, true);
    CHECK(code.decode(receive(code.encode(special), 0.5f)) == special);

    // The noise is much stronger than the signal
    int right = 0;
    for (int i = 0; i < 10; i++) {
        const Frame data = random_frame(bytes);
        right += code.decode(receive(code.encode(data), noise)) == data;
    }
    std::printf("1/%zu: %d of 10 repaired, noise %.0f times the signal\n", rate, right, noise);
    CHECK(right >= 9);

    // Too much noise, even for a perfect code
    const Frame data = random_frame(bytes);
    CHECK(code.decode(receive(code.encode(data), noise * 2)) != data);

    // TX and RX can be two programs: the same numbers give the same code
    CHECK(ProtographLDPC(protograph, copies).encode(data) == code.encode(data));
}

int main() {
    test_code(PROTOGRAPH_1_50, 50, 4000, 30);   // Eb/N0 = -0.8 dB. Limit: -1.52 dB, noise of 35
    test_code(PROTOGRAPH_1_100, 100, 4000, 60); // -0.8 dB. Limit: -1.55 dB, noise of 71

    const ProtographLDPC code(PROTOGRAPH_1_50, 160); // small: some loops cannot be removed, but it works
    const Frame data = random_frame(20);
    CHECK(code.decode(receive(code.encode(data), 4)) == data);

    bool threw = false;
    try { code.decode(std::vector<float>(100)); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    threw = false;
    try { ProtographLDPC(PROTOGRAPH_1_50, 100); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
