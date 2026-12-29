#include "link/link.hpp"
#include "interleaver/block_interleaver.hpp"
#include "interleaver/random_interleaver.hpp"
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

static const float NO_NOISE = 100.0f; // dB

static Frames random_frames(std::size_t count, std::size_t size) {
    Frames frames(count, Frame(size));
    for (Frame& frame : frames) frame.fill_random();
    return frames;
}

int main() {
    // Without noise, every combination gives the data back
    for (unsigned int order : {4, 16, 64, 256, 1024, 4096}) {
        for (InterleaverType type : {InterleaverType::None, InterleaverType::Block, InterleaverType::Random}) {
            for (bool scrambler : {false, true}) {
                Link link({order, type, scrambler, NO_NOISE});
                CHECK(link.get_modulation().get_order() == order);

                for (std::size_t size : {2, 5, 192}) { // 2 and 5 need padding with 4096-QAM
                    const Frames data = random_frames(4, size);
                    const LinkResult result = link.run(data);
                    CHECK(result.decoded == data);
                    CHECK(result.bit_errors == 0);
                }
            }
        }
    }

    // The settings really change what is sent
    const Frames data = random_frames(1, 100);
    auto on_air = [&](InterleaverType type, bool scrambler) {
        return QAM(16).demodulate(Link({16, type, scrambler, NO_NOISE}).run(data).rx_symbols, 100);
    };
    CHECK(on_air(InterleaverType::None, false) == data);
    CHECK(on_air(InterleaverType::Block, false) == BlockInterleaver().interleave(data));
    CHECK(on_air(InterleaverType::Random, false) == RandomInterleaver().interleave(data));
    CHECK(on_air(InterleaverType::None, true) != data);
    CHECK(on_air(InterleaverType::Block, true) != BlockInterleaver().interleave(data));

    // QPSK at 7 dB: theory gives 1.26 % of wrong bits
    const Frames many = random_frames(100, 1000);
    const LinkResult noisy = Link({4, InterleaverType::Block, true, 7.0f}).run(many);
    const double error_rate = static_cast<double>(noisy.bit_errors) / (100 * 1000 * 8);
    CHECK(error_rate > 0.0113 && error_rate < 0.0139);
    CHECK(noisy.decoded != many);

    // Invalid arguments
    Link link(LinkSettings{});
    CHECK(link.run({}).decoded.empty());
    CHECK_INVALID(link.run({Frame(4), Frame(5)}));
    CHECK_INVALID(link.run({Frame()}));
    CHECK_INVALID(Link({5, InterleaverType::None, false, NO_NOISE}));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
