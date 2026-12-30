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
            for (int i = 0; i < 2 * FEC_COUNT; i++) {
                const bool scrambler = i % 2;
                const FecType fec = static_cast<FecType>(i / 2);
                FrameCoder tx({order, type, scrambler, fec});
                FrameCoder rx({order, type, scrambler, fec});
                CHECK(tx.get_modulation().get_order() == order);

                for (std::size_t size : {2, 5, 192}) { // 2 and 5 need padding with 4096-QAM
                    const Frames data = random_frames(4, size);
                    CHECK(rx.decode(tx.encode(data), 4, size) == data);
                    CHECK(rx.count_symbols(size) == tx.encode({data[0]}).getsize());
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

    // Size of a packet with each error correction, in QPSK (4 symbols per byte)
    CHECK(FrameCoder({.qam_order = 4, .fec = FecType::None}).count_symbols(192) == 192 * 4);
    CHECK(FrameCoder({.qam_order = 4, .fec = FecType::Conv34}).count_symbols(192) == 257 * 4);
    CHECK(FrameCoder({.qam_order = 4, .fec = FecType::Ldpc34}).count_symbols(192) == 256 * 4);
    CHECK(FrameCoder({.qam_order = 4, .fec = FecType::Ldpc12}).count_symbols(192) == 384 * 4);

    // Some symbols are lost: only the error correction gives the data back
    for (int i = 0; i < FEC_COUNT; i++) {
        const FecType fec = static_cast<FecType>(i);
        FrameCoder coder({4, InterleaverType::Random, true, fec});
        const Frames sent_data = random_frames(3, 192);
        IQ symbols = coder.encode(sent_data);
        for (std::size_t k = 0; k < symbols.getsize(); k += 40) symbols.set_iq(k, 0, 0);
        CHECK((coder.decode(symbols, 3, 192) == sent_data) == (fec != FecType::None));
    }

    bool threw = false;
    try { FrameCoder({.fec = FecType::Ldpc34}).decode(IQ(10), 1, 192); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    threw = false;
    try { FrameCoder({5, InterleaverType::None, false}); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
