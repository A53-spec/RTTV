#include "link/frame_coder.hpp"

#include "interleaver/block_interleaver.hpp"
#include "interleaver/random_interleaver.hpp"

// DVB scrambler: 1 + x^14 + x^15
static const std::vector<std::size_t> SCRAMBLER_TAPS = {13, 14};
static const std::vector<bool> SCRAMBLER_SEED = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0};

FrameCoder::FrameCoder(const CoderSettings& settings)
    : qam(settings.qam_order), scrambler(SCRAMBLER_TAPS, SCRAMBLER_SEED), use_scrambler(settings.scrambler) {
    switch (settings.interleaver) {
        case InterleaverType::None: break;
        case InterleaverType::Block: interleaver = std::make_unique<BlockInterleaver>(); break;
        case InterleaverType::Random: interleaver = std::make_unique<RandomInterleaver>(); break;
    }
}

IQ FrameCoder::encode(const Frames& data) {
    Frames frames = data;

    if (interleaver) frames = interleaver->interleave(frames);
    if (use_scrambler) frames = scrambler.scramble(frames);

    return qam.modulate(frames);
}

Frames FrameCoder::decode(const IQ& symbols, std::size_t frame_count, std::size_t frame_size) {
    Frames frames = qam.demodulate(symbols, frame_size);
    frames.resize(frame_count); // above 256-QAM, the padding can add a byte at the end

    if (use_scrambler) frames = scrambler.descramble(frames);
    if (interleaver) frames = interleaver->deinterleave(frames);

    return frames;
}

const Modulation& FrameCoder::get_modulation() const {
    return qam;
}
