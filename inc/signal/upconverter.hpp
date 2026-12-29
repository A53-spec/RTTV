#pragma once

#include "signal/iq.hpp"

#include <complex>
#include <cstddef>
#include <vector>

/**
 * @class Upconverter
 * @brief Turns blocks of IQ samples into one continuous sound around a carrier frequency.
 *
 * Each block made by PulseShaper ends with the tail of its last pulses. The next block
 * is added on top of that tail, so there is no gap between them.
 */
class Upconverter {
    public:
        // Loud enough, but never above 1 with QAM signals
        static constexpr float LEVEL = 0.6f;

        // carrier: frequency divided by the sample rate, from 0 to 0.5
        explicit Upconverter(double carrier);

        // length: samples before the next block starts. The rest of the block is its tail
        std::vector<float> convert(const IQ& block, std::size_t length);

        // Last tail, when no other block follows
        std::vector<float> finish();
    private:
        std::vector<float> take(std::size_t count);

        double carrier;
        double phase = 0; // in turns, from 0 to 1
        std::vector<std::complex<float>> pending;
};
