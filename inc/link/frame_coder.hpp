#pragma once

#include "fec/fec.hpp"
#include "interleaver/interleaver.hpp"
#include "modulation/qam.hpp"
#include "scrambler/scrambler.hpp"

#include <memory>

enum class InterleaverType { None, Block, Random };
enum class FecType { None, Conv34, Ldpc34, Ldpc12 }; // error correction, with 3/4 or 1/2 of data

struct CoderSettings {
    unsigned int qam_order = 16;
    InterleaverType interleaver = InterleaverType::Block;
    bool scrambler = true;
    FecType fec = FecType::None;
};

// Null for None. Each LDPC code takes some time to build, the first time only
const Fec* get_fec(FecType type);

/**
 * @class FrameCoder
 * @brief Frames -> error correction -> interleaver -> scrambler -> QAM symbols, and back.
 */
class FrameCoder {
    public:
        explicit FrameCoder(const CoderSettings& settings);

        IQ encode(const Frames& data);

        // weights: how much each symbol can be trusted, for the error correction. Empty = all the same
        Frames decode(const IQ& symbols, std::size_t frame_count, std::size_t frame_size, const std::vector<float>& weights = {});

        // Number of symbols for one frame
        std::size_t count_symbols(std::size_t frame_size) const;

        const Modulation& get_modulation() const;
    private:
        Frames decode_fec(const IQ& symbols, std::size_t frame_count, std::size_t frame_size, const std::vector<float>& weights);
        std::size_t coded_size(std::size_t frame_size) const; // bytes sent for one frame

        const Fec* fec; // null when not used
        QAM qam;
        Scrambler scrambler;
        bool use_scrambler;
        std::unique_ptr<Interleaver> interleaver; // null when not used
};
