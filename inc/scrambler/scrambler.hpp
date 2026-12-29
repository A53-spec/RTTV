#pragma once

#include "signal/frame.hpp"
#include "signal/LFSR.hpp"

/**
 * @class Scrambler
 * @brief Provides methods to scramble and descramble Frames.
 *
 * With reset_each_frame, each frame can be descrambled alone. Without it, TX and
 * RX need separate objects, and one lost frame breaks all the following ones.
 */
class Scrambler {
    public:
        // Constructor: give taps + seed
        Scrambler(const std::vector<std::size_t>& taps, const std::vector<bool>& seed_bits, bool reset_each_frame = true);

        Frame frame_scramble(const Frame& input);
        Frame frame_descramble(const Frame& input);

        Frames scramble(const Frames& input);
        Frames descramble(const Frames& input);
    private:
        LFSR lfsr;
        std::vector<bool> seed;
        bool reset;
};