#pragma once

#include "fec/fec.hpp"
#include "interleaver/interleaver.hpp"
#include "modulation/qam.hpp"
#include "scrambler/scrambler.hpp"

#include <memory>

enum class InterleaverType { None, Block, Random };

// Error correction. The numbers are the part of data: Ldpc34 sends 3 bits of data in 4 bits.
// They are written in the header of the packets: add the new ones at the end
enum class FecType { None, Conv34, Ldpc34, Ldpc12, Ldpc14, Ldpc25, Ldpc23, Ldpc45, Ldpc89 };
static constexpr int FEC_COUNT = 9;

// Irregular repairs more than Regular. Long is irregular with up to 4 packets in each LDPC
// block: a bit better against noise, but they are repaired or lost together
enum class LdpcType { Regular, Irregular, Long };

static constexpr std::size_t LDPC_DATA_SIZE = 192; // bytes, for one packet

struct CoderSettings {
    unsigned int qam_order = 16;
    InterleaverType interleaver = InterleaverType::Block;
    bool scrambler = true;
    FecType fec = FecType::None;
    LdpcType ldpc = LdpcType::Irregular; // only used by the LDPC codes

    bool operator==(const CoderSettings&) const = default;
};

// Null for None. packets: 1, 2 or 4, for LdpcType::Long. Each LDPC code takes some time to build,
// the first time only
const Fec* get_fec(FecType type, LdpcType ldpc = LdpcType::Irregular, std::size_t packets = 1);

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

        const Fec* find_fec(std::size_t frame_size) const; // null when not used

        CoderSettings settings;
        QAM qam;
        Scrambler scrambler;
        bool use_scrambler;
        std::unique_ptr<Interleaver> interleaver; // null when not used
};
