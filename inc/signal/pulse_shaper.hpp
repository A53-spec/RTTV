#pragma once

#include "signal/iq.hpp"

#include <cstddef>
#include <vector>

/**
 * @class PulseShaper
 * @brief Root raised cosine filter: turns symbols into a signal with a limited bandwidth, and back.
 *
 * TX and RX both use the same filter. Together they give each symbol back without
 * interference from its neighbours.
 */
class PulseShaper {
    public:
        static constexpr std::size_t SAMPLES_PER_SYMBOL = 4;
        static constexpr float ROLLOFF = 0.25f; // the signal is (1 + ROLLOFF) / SAMPLES_PER_SYMBOL wide

        PulseShaper();

        IQ shape(const IQ& symbols) const;   // TX: symbols -> samples
        IQ unshape(const IQ& samples) const; // RX: samples from shape() -> symbols
    private:
        std::vector<float> filter; // symmetric, energy of 1
};
