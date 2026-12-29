#include "modulation/qam.hpp"
#include <cmath>
#include <cstdio>
#include <memory>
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
using Point = std::complex<float>;

static bool close(Point a, Point b) { return std::abs(a - b) < 1e-5f; }

// Every symbol of the constellation in order: 0, 1, 2, ...
static Frames all_symbols(unsigned int order, unsigned int bits) {
    Frame frame(order * bits / 8);
    for (std::size_t i = 0; i < order * bits; i++) {
        bool bit = ((i / bits) >> (bits - 1 - i % bits)) & 1;
        frame.setbit(i / 8, 7 - i % 8, bit);
    }
    return {frame};
}

// The sizes tested are multiples of size_step bytes
static void test_constellation(unsigned int order, unsigned int bits, std::size_t size_step = 1) {
    QAM qam(order);
    CHECK(qam.get_order() == order);

    const Frames data = all_symbols(order, bits);
    const IQ points = qam.modulate(data);
    CHECK(points.getsize() == order);

    // Half the distance between two neighbours, for an average power of 1
    const float half = std::sqrt(3.0f / (2.0f * static_cast<float>(order - 1)));

    float power = 0;
    std::size_t neighbours = 0;
    bool gray = true;
    bool nearest = true;
    for (unsigned int a = 0; a < order; a++) {
        power += std::norm(points.get_iq(a));
        nearest &= close(qam.nearest(points.get_iq(a) + Point(0.9f * half, -0.9f * half)), points.get_iq(a));

        for (unsigned int b = 0; b < a; b++) {
            float distance = std::abs(points.get_iq(a) - points.get_iq(b));
            CHECK(distance > 1.99f * half);
            if (distance < 2.01f * half) {
                neighbours++;
                unsigned int diff = a ^ b;
                gray &= (diff & (diff - 1)) == 0; // only one bit differs
            }
        }
    }
    const std::size_t root = static_cast<std::size_t>(std::lround(std::sqrt(order)));
    CHECK(std::abs(power / static_cast<float>(order) - 1) < 1e-3f);
    CHECK(neighbours == 2 * root * (root - 1)); // a full square grid
    CHECK(gray);
    CHECK(nearest);

    // Noise smaller than half the distance changes nothing
    for (Point noise : {Point(0.9f, 0.9f), Point(-0.9f, 0.9f), Point(0.9f, -0.9f), Point(-0.9f, -0.9f)}) {
        IQ noisy(points);
        for (std::size_t i = 0; i < noisy.getsize(); i++) noisy.set_iq(i, points.get_iq(i) + noise * half);
        CHECK(qam.demodulate(noisy, data[0].getsize()) == data);
    }

    // The soft bits have the right sign, and are smaller close to the limit between two points
    const std::vector<float> soft = qam.soft_demodulate(points);
    CHECK(soft.size() == order * bits);
    bool signs = true;
    for (std::size_t i = 0; i < soft.size(); i++) signs &= (soft[i] < 0) == data[0].getbit(i / 8, i % 8) && soft[i] != 0;
    CHECK(signs);
    IQ unsure(points);
    for (std::size_t i = 0; i < unsure.getsize(); i++) unsure.set_iq(i, points.get_iq(i) + Point(0.9f, 0.9f) * half);
    const std::vector<float> less_sure = qam.soft_demodulate(unsure);
    float smallest = 100;
    float smallest_unsure = 100;
    for (std::size_t i = 0; i < soft.size(); i++) {
        signs &= (less_sure[i] < 0) == (soft[i] < 0);
        smallest = std::min(smallest, std::abs(soft[i]));
        smallest_unsure = std::min(smallest_unsure, std::abs(less_sure[i]));
    }
    CHECK(signs);
    CHECK(std::abs(smallest - 4) < 0.1f);
    CHECK(std::abs(smallest_unsure - 0.4f) < 0.1f);

    // Every size comes back, even when the last symbol needs padding
    for (std::size_t size = size_step; size <= 50 * size_step; size += size_step) {
        Frame frame(size);
        frame.fill_random();
        const IQ signal = qam.modulate({frame});
        CHECK(signal.getsize() == (size * 8 + bits - 1) / bits);
        CHECK(qam.demodulate(signal, size) == Frames{frame});
    }
}

int main() {
    // QPSK, worked out by hand: first bit is Q, second bit is I. 0x1B = 00 01 10 11
    QAM qpsk(4);
    const float q = std::sqrt(0.5f);
    const IQ s4 = qpsk.modulate({Frame(Bytes{0x1B})});
    CHECK(s4.getsize() == 4);
    CHECK(close(s4.get_iq(0), {-q, -q}));
    CHECK(close(s4.get_iq(1), {q, -q}));
    CHECK(close(s4.get_iq(2), {-q, q}));
    CHECK(close(s4.get_iq(3), {q, q}));

    // 16-QAM: two bits for Q then two for I, with 00 01 11 10 = -3 -1 1 3. 0x2D = 0010 1101
    const float u = std::sqrt(0.1f);
    const IQ s16 = QAM(16).modulate({Frame(Bytes{0x2D})});
    CHECK(s16.getsize() == 2);
    CHECK(close(s16.get_iq(0), {3 * u, -3 * u}));
    CHECK(close(s16.get_iq(1), {-u, u}));

    test_constellation(4, 2);
    test_constellation(16, 4);
    test_constellation(64, 6);
    test_constellation(256, 8);
    test_constellation(4096, 12, 3); // 2 symbols are 3 bytes. Other sizes can gain a zero byte

    // Frames are joined, then cut again every frame_size bytes. The last one can be shorter
    const Frames input = {Frame(Bytes{1, 2, 3}), Frame(), Frame(Bytes{4, 5})};
    const IQ signal = qpsk.modulate(input);
    CHECK(qpsk.demodulate(signal, 2) == Frames({Frame(Bytes{1, 2}), Frame(Bytes{3, 4}), Frame(Bytes{5})}));
    CHECK(qpsk.demodulate(signal, 100) == Frames{Frame(Bytes{1, 2, 3, 4, 5})});

    // Nothing to send
    CHECK(qpsk.soft_demodulate(IQ()).empty());

    // Weights: a symbol that is not trusted gives soft bits closer to zero
    const std::vector<float> same = qpsk.soft_demodulate(s4);
    const std::vector<float> weighted = qpsk.soft_demodulate(s4, {1, 0.5f, 0, 1}); // 2 bits per symbol, bit 7 first
    CHECK(weighted[7] == same[7] && weighted[5] == same[5] / 2 && weighted[3] == 0 && weighted[0] == same[0]);
    CHECK_INVALID(qpsk.soft_demodulate(s4, {1, 1}));
    CHECK(qpsk.modulate({}).getsize() == 0);
    CHECK(qpsk.demodulate(IQ(), 2).empty());

    // Through the base class
    std::unique_ptr<Modulation> modulation = std::make_unique<QAM>(16);
    CHECK(modulation->get_order() == 16);
    CHECK(modulation->demodulate(modulation->modulate(input), 5) == Frames{Frame(Bytes{1, 2, 3, 4, 5})});
    CHECK(close(modulation->nearest({10, 10}), {3 * u, 3 * u}));

    // Invalid arguments: only powers of 4 are allowed
    for (unsigned int order : {0, 1, 2, 8, 32, 36, 100}) CHECK_INVALID(QAM(order));
    CHECK_INVALID(qpsk.demodulate(signal, 0));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
