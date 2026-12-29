#include "scrambler/scrambler.hpp"

Scrambler::Scrambler(const std::vector<std::size_t>& taps, const std::vector<bool>& seed_bits, bool reset_each_frame) : lfsr(seed_bits.size(), taps, seed_bits), seed(seed_bits), reset(reset_each_frame) {

}

Frame Scrambler::frame_scramble(const Frame& input) {
    Frame output = input;

    if (reset) {
        lfsr.setSeed(seed);
    }

    std::size_t num_bytes = input.getsize();

    for (std::size_t byte = 0; byte < num_bytes; ++byte) {
        for (std::size_t bit = 0; bit < 8; ++bit) {

            bool data_bit = input.getbit(byte, bit);
            bool pn_bit   = lfsr.step();

            output.setbit(byte, bit, data_bit ^ pn_bit);
        }
    }

    return output;
}

Frame Scrambler::frame_descramble(const Frame& input) {
    return frame_scramble(input);
}

Frames Scrambler::scramble(const Frames& input) {
    Frames output;
    output.reserve(input.size());

    for (const auto& frame : input) {
        output.push_back(frame_scramble(frame));
    }

    return output;
}

Frames Scrambler::descramble(const Frames& input) {
    Frames output;
    output.reserve(input.size());

    for (const auto& frame : input) {
        output.push_back(frame_descramble(frame));
    }

    return output;
}