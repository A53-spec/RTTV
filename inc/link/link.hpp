#pragma once

#include "interleaver/interleaver.hpp"
#include "modulation/qam.hpp"
#include "scrambler/scrambler.hpp"

#include <memory>
#include <random>

enum class InterleaverType { None, Block, Random };

struct LinkSettings {
    unsigned int qam_order = 16;
    InterleaverType interleaver = InterleaverType::Block;
    bool scrambler = true;
    float snr_db = 20.0f; // signal power / noise power, per symbol
};

struct LinkResult {
    IQ received;                // symbols after the noise
    Frames decoded;             // same number and size of frames as the data sent
    std::size_t bit_errors = 0;
};

/**
 * @class Link
 * @brief Simulated transmitter, noisy channel and receiver.
 *
 * TX: interleaver -> scrambler -> QAM. RX does the same in reverse.
 */
class Link {
    public:
        explicit Link(const LinkSettings& settings);

        // Send frames and receive them. All the frames must have the same size
        LinkResult run(const Frames& data);

        const Modulation& get_modulation() const;
    private:
        IQ transmit(const Frames& data);
        void add_noise(IQ& signal);
        Frames receive(const IQ& signal, std::size_t frame_count, std::size_t frame_size);

        LinkSettings settings;
        QAM qam;
        Scrambler scrambler;
        std::unique_ptr<Interleaver> interleaver; // null when not used
        std::mt19937 rng;
};
