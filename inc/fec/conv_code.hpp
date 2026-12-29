#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

/**
 * @class ConvCode
 * @brief Convolutional code (171, 133) of rate 3/4, with a soft Viterbi decoder.
 *
 * It adds 1 bit for each 3 bits, and RX uses them to repair the wrong ones.
 * Bits are stored one per byte.
 */
class ConvCode {
public:
    static constexpr std::size_t TAIL = 6; // zeros needed at the end of the bits to encode

    // Bits sent for a number of bits to encode, tail included. Must be a multiple of 3
    static constexpr std::size_t coded_size(std::size_t bits) { return bits / 3 * 4; }

    static std::vector<uint8_t> encode(const std::vector<uint8_t>& bits);

    // Soft bits: positive = 0, negative = 1, close to zero = not sure
    static std::vector<uint8_t> decode(const std::vector<float>& soft_bits);
};
