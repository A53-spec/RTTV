#include "link/frame_coder.hpp"

#include "fec/conv_fec.hpp"
#include "fec/ldpc.hpp"
#include "interleaver/block_interleaver.hpp"
#include "interleaver/random_interleaver.hpp"

#include <bit>
#include <numeric>
#include <stdexcept>

// DVB scrambler: 1 + x^14 + x^15
static const std::vector<std::size_t> SCRAMBLER_TAPS = {13, 14};
static const std::vector<bool> SCRAMBLER_SEED = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0};

// Both LDPC codes have blocks of 192 bytes of data, like the packets
const Fec* get_fec(FecType type) {
    switch (type) {
        case FecType::None: break;
        case FecType::Conv34: { static const ConvFec code; return &code; }
        case FecType::Ldpc34: { static const LDPC code(2048, 3, 12); return &code; }
        case FecType::Ldpc12: { static const LDPC code(3072, 3, 6); return &code; }
    }
    return nullptr;
}

FrameCoder::FrameCoder(const CoderSettings& settings)
    : fec(get_fec(settings.fec)), qam(settings.qam_order), scrambler(SCRAMBLER_TAPS, SCRAMBLER_SEED), use_scrambler(settings.scrambler) {
    switch (settings.interleaver) {
        case InterleaverType::None: break;
        case InterleaverType::Block: interleaver = std::make_unique<BlockInterleaver>(); break;
        case InterleaverType::Random: interleaver = std::make_unique<RandomInterleaver>(); break;
    }
}

IQ FrameCoder::encode(const Frames& data) {
    Frames frames = data;

    if (fec) {
        for (Frame& frame : frames) frame = fec->encode(frame);
    }
    if (interleaver) frames = interleaver->interleave(frames);
    if (use_scrambler) frames = scrambler.scramble(frames);

    return qam.modulate(frames);
}

Frames FrameCoder::decode(const IQ& symbols, std::size_t frame_count, std::size_t frame_size, const std::vector<float>& weights) {
    if (fec) return decode_fec(symbols, frame_count, frame_size, weights);

    Frames frames = qam.demodulate(symbols, frame_size);
    frames.resize(frame_count); // above 256-QAM, the padding can add a byte at the end

    if (use_scrambler) frames = scrambler.descramble(frames);
    if (interleaver) frames = interleaver->deinterleave(frames);

    return frames;
}

// Same steps, but on soft bits: the error correction repairs more when it knows which bits are not sure
Frames FrameCoder::decode_fec(const IQ& symbols, std::size_t frame_count, std::size_t frame_size, const std::vector<float>& weights) {
    const std::vector<float> received = qam.soft_demodulate(symbols, weights);
    const std::size_t size = coded_size(frame_size);
    if (received.size() < frame_count * size * 8) {
        throw std::invalid_argument("Not enough symbols to decode the frames");
    }

    // Scrambling zeros gives the bits that TX has flipped
    Frame flipped(size);
    if (use_scrambler) flipped = scrambler.frame_scramble(flipped);

    std::vector<std::size_t> indices(size);
    std::iota(indices.begin(), indices.end(), std::size_t{0});
    if (interleaver) indices = interleaver->get_indices(size);

    Frames frames;
    for (std::size_t frame = 0; frame < frame_count; frame++) {
        std::vector<float> soft_bits(size * 8);
        for (std::size_t byte = 0; byte < size; byte++) {
            for (std::size_t bit = 0; bit < 8; bit++) {
                const float value = received[(frame * size + byte) * 8 + bit];
                soft_bits[indices[byte] * 8 + bit] = flipped.getbit(byte, bit) ? -value : value;
            }
        }

        const Frame decoded = fec->decode(soft_bits);
        frames.push_back(Frame(decoded.data(), frame_size)); // without the zeros added to fill the last block
    }
    return frames;
}

std::size_t FrameCoder::coded_size(std::size_t frame_size) const {
    return fec ? fec->encode(Frame(frame_size)).getsize() : frame_size;
}

std::size_t FrameCoder::count_symbols(std::size_t frame_size) const {
    const std::size_t bits = static_cast<std::size_t>(std::countr_zero(qam.get_order())); // in each symbol
    return (coded_size(frame_size) * 8 + bits - 1) / bits;
}

const Modulation& FrameCoder::get_modulation() const {
    return qam;
}
