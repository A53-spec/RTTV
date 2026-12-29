#pragma once

#include "interleaver/interleaver.hpp"
#include "modulation/qam.hpp"
#include "scrambler/scrambler.hpp"
#include "signal/pulse_shaper.hpp"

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
    IQ tx_symbols;
    IQ tx_samples;              // signal sent, after the pulse shaping
    IQ rx_samples;              // signal received, with the noise
    IQ rx_symbols;
    Frames decoded;             // same number and size of frames as the data sent
    std::size_t bit_errors = 0;
};

/**
 * @class Link
 * @brief Simulated transmitter, noisy channel and receiver.
 *
 * TX: interleaver -> scrambler -> QAM -> pulse shaping. RX does the same in reverse.
 */
class Link {
    public:
        explicit Link(const LinkSettings& settings);

        // Send frames and receive them. All the frames must have the same size
        LinkResult run(const Frames& data);

        const Modulation& get_modulation() const;
    private:
        IQ modulate(const Frames& data);
        void add_noise(IQ& signal);
        Frames demodulate(const IQ& symbols, std::size_t frame_count, std::size_t frame_size);

        LinkSettings settings;
        QAM qam;
        Scrambler scrambler;
        PulseShaper pulse_shaper;
        std::unique_ptr<Interleaver> interleaver; // null when not used
        std::mt19937 rng;
};
