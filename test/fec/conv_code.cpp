#include "fec/conv_code.hpp"
#include "fec/conv_fec.hpp"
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

int main() {
    // The code itself: 4 bits sent for 3
    const std::vector<uint8_t> bits = {1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
    const std::vector<uint8_t> coded = ConvCode::encode(bits);
    CHECK(coded.size() == 16 && ConvCode::coded_size(bits.size()) == 16);
    std::vector<float> soft_bits;
    for (uint8_t bit : coded) soft_bits.push_back(bit ? -1.0f : 1.0f);
    CHECK(ConvCode::decode(soft_bits) == bits);

    // With frames, every size comes back
    const ConvFec fec;
    for (std::size_t size = 0; size <= 200; size++) {
        const Frame data = random_frame(size);
        CHECK(fec.decode(receive(fec.encode(data), 0)) == data);
    }
    CHECK(fec.encode(Frame(192)).getsize() == 257);

    // One wrong bit is always repaired, wherever it is
    const Frame data = random_frame(20);
    const std::vector<float> clean = receive(fec.encode(data), 0);
    for (std::size_t i = 0; i < clean.size(); i++) {
        std::vector<float> wrong = clean;
        wrong[i] = -wrong[i];
        CHECK(fec.decode(wrong) == data);
    }

    // Noise: about 1 % of the bits are wrong, then far too many
    int right = 0;
    for (int i = 0; i < 50; i++) {
        const Frame frame = random_frame(192);
        right += fec.decode(receive(fec.encode(frame), 0.44f)) == frame;
        CHECK(fec.decode(receive(fec.encode(frame), 2)) != frame);
    }
    std::printf("%d of 50 repaired\n", right);
    CHECK(right >= 44);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
