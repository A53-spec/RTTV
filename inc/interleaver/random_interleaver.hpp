#pragma once

#include "interleaver/interleaver.hpp"

/**
 * @class RandomInterleaver
 * @brief Provides methods to interleave and deinterleave Frames with a random type interleaver/deinterleaver.
 */
class RandomInterleaver : public Interleaver {
    public:

        Frame frame_interleave(const Frame& input, const std::vector<std::size_t>& indices) override;
        Frame frame_deinterleave(const Frame& input, const std::vector<std::size_t>& indices) override;

        Frames interleave(const Frames& input) override;
        Frames deinterleave(const Frames& input) override;

        std::vector<std::size_t> get_indices(std::size_t frame_size) const override { return compute_indices(frame_size); }
    private:
        static std::vector<std::size_t> compute_indices(std::size_t frame_size);
        static void debug_print_indices(std::size_t frame_size);
};