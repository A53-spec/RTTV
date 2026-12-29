#include "fec/ldpc.hpp"
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

// What RX gets: +1 for a 0 and -1 for a 1, with some noise
static std::vector<float> receive(const Frame& coded, float noise) {
    static std::mt19937 rng(1);
    std::normal_distribution<float> random(0, 1);
    std::vector<float> soft_bits(coded.getsize() * 8);
    for (std::size_t i = 0; i < soft_bits.size(); i++) soft_bits[i] = (coded.getbit(i / 8, i % 8) ? -1.0f : 1.0f) + noise * random(rng);
    return soft_bits;
}

static Frame random_frame(std::size_t size) {
    Frame frame(size);
    frame.fill_random();
    return frame;
}

// noise: a level that the code must repair
static void test_code(const LDPC& code, std::size_t block_bytes, float noise) {
    CHECK(code.data_bits() == 192 * 8);
    CHECK(code.block_bits() == block_bytes * 8);

    // The data is at the start of the block, without change
    const Frame data = random_frame(192);
    const Frame coded = code.encode(data);
    CHECK(coded.getsize() == block_bytes);
    CHECK(Frame(coded.data(), 192) == data);
    CHECK(code.decode(receive(coded, 0)) == data);

    // Several blocks, the last one filled with zeros
    const Frame longer = random_frame(500);
    const Frame decoded = code.decode(receive(code.encode(longer), 0));
    CHECK(decoded.getsize() == 3 * 192);
    CHECK(Frame(decoded.data(), 500) == longer);

    // One wrong bit is always repaired, wherever it is
    const std::vector<float> clean = receive(coded, 0);
    for (std::size_t i = 0; i < clean.size(); i += 5) {
        std::vector<float> wrong = clean;
        wrong[i] = -wrong[i];
        CHECK(code.decode(wrong) == data);
    }

    int right = 0;
    for (int i = 0; i < 50; i++) {
        const Frame frame = random_frame(192);
        right += code.decode(receive(code.encode(frame), noise)) == frame;
        CHECK(code.decode(receive(code.encode(frame), 2)) != frame);
    }
    std::printf("%d of 50 repaired\n", right);
    CHECK(right >= 44);
}

int main() {
    // The two codes of the link: 3 % and 7 % of the bits are wrong
    const LDPC fast(2048, 3, 12);
    const LDPC strong(3072, 3, 6);
    test_code(fast, 256, 0.53f);
    test_code(strong, 384, 0.68f);

    // TX and RX can be two programs: the same numbers give the same code
    const Frame data = random_frame(192);
    CHECK(LDPC(2048, 3, 12).encode(data) == fast.encode(data));

    // Incomplete block
    bool threw = false;
    try { fast.decode(std::vector<float>(100)); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
