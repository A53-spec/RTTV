#include "link/frame_coder.hpp"

#include "fec/conv_fec.hpp"
#include "fec/ldpc.hpp"
#include "interleaver/block_interleaver.hpp"
#include "interleaver/random_interleaver.hpp"

#include <bit>
#include <mutex>
#include <numeric>
#include <stdexcept>

// DVB scrambler: 1 + x^14 + x^15
static const std::vector<std::size_t> SCRAMBLER_TAPS = {13, 14};
static const std::vector<bool> SCRAMBLER_SEED = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0};

static std::unique_ptr<Fec> make_regular(FecType type) {
    switch (type) {
        case FecType::None: break;
        case FecType::Conv34: return std::make_unique<ConvFec>();
        case FecType::Ldpc14: return std::make_unique<LDPC>(6144, 3, 4);
        case FecType::Ldpc25: return std::make_unique<LDPC>(3840, 3, 5);
        case FecType::Ldpc12: return std::make_unique<LDPC>(3072, 3, 6);
        case FecType::Ldpc23: return std::make_unique<LDPC>(2304, 3, 9);
        case FecType::Ldpc34: return std::make_unique<LDPC>(2048, 3, 12);
        case FecType::Ldpc45: return std::make_unique<LDPC>(1920, 3, 15);
        case FecType::Ldpc89: return std::make_unique<LDPC>(1728, 3, 27);
    }
    return nullptr;
}

// Bits of data, checks, bits of data in many checks, how many checks: found by trying many values
static std::unique_ptr<Fec> make_irregular(FecType type, std::size_t packets) {
    const std::size_t data = packets * LDPC_DATA_SIZE * 8;
    auto make = [&](std::size_t checks, double strong, std::size_t strong_checks, float scale = 0.8f) {
        return std::make_unique<LDPC>(LDPC::Irregular{data, checks, static_cast<std::size_t>(strong * static_cast<double>(data)), strong_checks, scale});
    };
    switch (type) {
        case FecType::Ldpc14: return make(3 * data, 0.33, 12, 0.95f);
        case FecType::Ldpc25: return make(data * 3 / 2, 0.33, 8, 0.85f);
        case FecType::Ldpc12: return make(data, 0.3, 9);
        case FecType::Ldpc23: return make(data / 2, 0.15, 10);
        case FecType::Ldpc34: return make(data / 3, 0.15, 9);
        case FecType::Ldpc45: return make(data / 4, 0.15, 9);
        case FecType::Ldpc89: return make(data / 8, 0.15, 8);
        default: return make_regular(type); // not an LDPC code
    }
}

const Fec* get_fec(FecType type, LdpcType ldpc, std::size_t packets) {
    struct Code {
        std::once_flag built; // several threads can ask for the same code
        std::unique_ptr<Fec> fec;
    };
    static Code codes[FEC_COUNT][4]; // regular, then irregular for 1, 2 and 4 packets

    const std::size_t kind = ldpc == LdpcType::Regular ? 0 : static_cast<std::size_t>(std::bit_width(packets));
    Code& code = codes[static_cast<std::size_t>(type)][kind];
    std::call_once(code.built, [&] { code.fec = kind == 0 ? make_regular(type) : make_irregular(type, packets); });
    return code.fec.get();
}

FrameCoder::FrameCoder(const CoderSettings& new_settings)
    : settings(new_settings), qam(settings.qam_order), scrambler(SCRAMBLER_TAPS, SCRAMBLER_SEED), use_scrambler(settings.scrambler) {
    switch (settings.interleaver) {
        case InterleaverType::None: break;
        case InterleaverType::Block: interleaver = std::make_unique<BlockInterleaver>(); break;
        case InterleaverType::Random: interleaver = std::make_unique<RandomInterleaver>(); break;
    }
}

const Fec* FrameCoder::find_fec(std::size_t frame_size) const {
    const bool several = settings.ldpc == LdpcType::Long && (frame_size == 2 * LDPC_DATA_SIZE || frame_size == 4 * LDPC_DATA_SIZE);
    return get_fec(settings.fec, settings.ldpc, several ? frame_size / LDPC_DATA_SIZE : 1);
}

IQ FrameCoder::encode(const Frames& data) {
    Frames frames = data;

    for (Frame& frame : frames) {
        if (const Fec* fec = find_fec(frame.getsize())) frame = fec->encode(frame);
    }
    if (interleaver) frames = interleaver->interleave(frames);
    if (use_scrambler) frames = scrambler.scramble(frames);

    return qam.modulate(frames);
}

Frames FrameCoder::decode(const IQ& symbols, std::size_t frame_count, std::size_t frame_size, const std::vector<float>& weights) {
    if (settings.fec != FecType::None) return decode_fec(symbols, frame_count, frame_size, weights);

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

        const Frame decoded = find_fec(frame_size)->decode(soft_bits);
        frames.push_back(Frame(decoded.data(), frame_size)); // without the zeros added to fill the last block
    }
    return frames;
}

std::size_t FrameCoder::coded_size(std::size_t frame_size) const {
    const Fec* fec = find_fec(frame_size);
    return fec ? fec->encode(Frame(frame_size)).getsize() : frame_size;
}

std::size_t FrameCoder::count_symbols(std::size_t frame_size) const {
    const std::size_t bits = static_cast<std::size_t>(std::countr_zero(qam.get_order())); // in each symbol
    return (coded_size(frame_size) * 8 + bits - 1) / bits;
}

const Modulation& FrameCoder::get_modulation() const {
    return qam;
}
