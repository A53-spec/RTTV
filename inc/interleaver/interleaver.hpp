#pragma once

#include "signal/frame.hpp"
#include <vector>

/**
 * @class Interleaver
 * @brief Provides methods to interleave and deinterleave Frames.
 */
class Interleaver {
    public:
        virtual ~Interleaver() = default;

        virtual Frame frame_interleave(const Frame& input, const std::vector<std::size_t>& indices) = 0;
        virtual Frame frame_deinterleave(const Frame& input, const std::vector<std::size_t>& indices) = 0;
    
        virtual Frames interleave(const Frames& input) = 0;
        virtual Frames deinterleave(const Frames& input) = 0;

        // For each byte sent, its index in the original frame
        virtual std::vector<std::size_t> get_indices(std::size_t frame_size) const = 0;
    private:
};