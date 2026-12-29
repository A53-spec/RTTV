#include "link/frame_coder.hpp"
#include "interleaver/block_interleaver.hpp"
#include "interleaver/random_interleaver.hpp"
#include <cstdio>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static Frames random_frames(std::size_t count, std::size_t size) {
    Frames frames(count, Frame(size));
    for (Frame& frame : frames) frame.fill_random();
    return frames;
}

int main() {
    // Every combination gives the data back
    for (unsigned int order : {4, 16, 64, 256, 1024, 4096}) {
        for (InterleaverType type : {InterleaverType::None, InterleaverType::Block, InterleaverType::Random}) {
            for (bool scrambler : {false, true}) {
                FrameCoder tx({order, type, scrambler});
                FrameCoder rx({order, type, scrambler});
                CHECK(tx.get_modulation().get_order() == order);

                for (std::size_t size : {2, 5, 192}) { // 2 and 5 need padding with 4096-QAM
                    const Frames data = random_frames(4, size);
                    CHECK(rx.decode(tx.encode(data), 4, size) == data);
                }
            }
        }
    }

    // The settings really change what is sent
    const Frames data = random_frames(1, 100);
    auto sent = [&](InterleaverType type, bool scrambler) {
        return QAM(16).demodulate(FrameCoder({16, type, scrambler}).encode(data), 100);
    };
    CHECK(sent(InterleaverType::None, false) == data);
    CHECK(sent(InterleaverType::Block, false) == BlockInterleaver().interleave(data));
    CHECK(sent(InterleaverType::Random, false) == RandomInterleaver().interleave(data));
    CHECK(sent(InterleaverType::None, true) != data);
    CHECK(sent(InterleaverType::Block, true) != BlockInterleaver().interleave(data));

    bool threw = false;
    try { FrameCoder({5, InterleaverType::None, false}); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
