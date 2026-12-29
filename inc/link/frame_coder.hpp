#pragma once

#include "interleaver/interleaver.hpp"
#include "modulation/qam.hpp"
#include "scrambler/scrambler.hpp"

#include <memory>

enum class InterleaverType { None, Block, Random };

struct CoderSettings {
    unsigned int qam_order = 16;
    InterleaverType interleaver = InterleaverType::Block;
    bool scrambler = true;
};

/**
 * @class FrameCoder
 * @brief Frames -> interleaver -> scrambler -> QAM symbols, and back.
 */
class FrameCoder {
    public:
        explicit FrameCoder(const CoderSettings& settings);

        IQ encode(const Frames& data);
        Frames decode(const IQ& symbols, std::size_t frame_count, std::size_t frame_size);

        const Modulation& get_modulation() const;
    private:
        QAM qam;
        Scrambler scrambler;
        bool use_scrambler;
        std::unique_ptr<Interleaver> interleaver; // null when not used
};
