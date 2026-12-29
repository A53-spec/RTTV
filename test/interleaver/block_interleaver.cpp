#include "interleaver/block_interleaver.hpp"
#include <cstdio>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define CHECK_THROWS(type, expr) \
    do { \
        bool threw = false; \
        try { (void)(expr); } catch (const type&) { threw = true; } \
        if (!threw) { std::printf("FAIL line %d: %s did not throw\n", __LINE__, #expr); failures++; } \
    } while (0)

using Bytes = std::vector<uint8_t>;
using Indices = std::vector<std::size_t>;

// Frame containing 0, 1, 2, ...
static Frame counting(std::size_t size) {
    Frame frame(size);
    for (std::size_t i = 0; i < size; i++) frame[i] = static_cast<uint8_t>(i);
    return frame;
}

int main() {
    BlockInterleaver interleaver;

    // Known orders: written row by row, read column by column
    const Frame square(Bytes{0, 3, 6, 1, 4, 7, 2, 5, 8});            // 3 x 3
    const Frame incomplete(Bytes{0, 4, 8, 1, 5, 9, 2, 6, 3, 7});     // 3 x 4, 2 missing
    CHECK(interleaver.interleave({counting(9)}) == Frames{square});
    CHECK(interleaver.interleave({counting(10)}) == Frames{incomplete});

    // Several frames of different sizes are handled separately
    const Frames mixed = {counting(10), counting(0), counting(9)};
    CHECK(interleaver.interleave(mixed) == Frames({incomplete, Frame(), square}));
    CHECK(interleaver.interleave({}).empty());
    CHECK(interleaver.deinterleave({}).empty());

    // A receiver that never interleaved anything can deinterleave
    BlockInterleaver receiver;
    CHECK(receiver.deinterleave({incomplete, Frame(), square}) == mixed);

    // Every size comes back unchanged
    for (std::size_t size = 0; size <= 300; size++) {
        Frame frame(size);
        frame.fill_random();
        if (receiver.deinterleave(interleaver.interleave({frame})) != Frames{frame}) {
            std::printf("FAIL: size %zu does not come back\n", size);
            failures++;
        }
    }

    // Single frame with our own indices
    const Frame abc(Bytes{10, 20, 30});
    const Frame shuffled(Bytes{30, 10, 20});
    CHECK(interleaver.frame_interleave(abc, {2, 0, 1}) == shuffled);
    CHECK(interleaver.frame_deinterleave(shuffled, {2, 0, 1}) == abc);

    // Wrong indices must throw
    CHECK_THROWS(std::invalid_argument, interleaver.frame_interleave(abc, Indices{0, 1}));
    CHECK_THROWS(std::invalid_argument, interleaver.frame_interleave(abc, Indices{0, 1, 2, 0}));
    CHECK_THROWS(std::invalid_argument, interleaver.frame_deinterleave(abc, Indices{0, 1}));
    CHECK_THROWS(std::invalid_argument, interleaver.frame_deinterleave(abc, Indices{0, 1, 2, 0}));
    CHECK_THROWS(std::out_of_range, interleaver.frame_interleave(abc, Indices{0, 1, 3}));
    CHECK_THROWS(std::out_of_range, interleaver.frame_deinterleave(abc, Indices{0, 1, 3}));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
