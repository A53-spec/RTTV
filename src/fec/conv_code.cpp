#include "fec/conv_code.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <stdexcept>

static constexpr unsigned int STATES = 64; // the last 6 bits

// The code makes 2 bits (A and B) for each bit. For rate 3/4, 2 of each 6 are not sent
static constexpr std::array<bool, 3> SEND_A = {true, true, false};
static constexpr std::array<bool, 3> SEND_B = {true, false, true};

static uint8_t output_a(unsigned int window) {
    return static_cast<uint8_t>(std::popcount(window & 0171u) & 1);
}

static uint8_t output_b(unsigned int window) {
    return static_cast<uint8_t>(std::popcount(window & 0133u) & 1);
}

std::vector<uint8_t> ConvCode::encode(const std::vector<uint8_t>& bits) {
    if (bits.size() % 3 != 0) {
        throw std::invalid_argument("ConvCode: the number of bits must be a multiple of 3");
    }

    std::vector<uint8_t> coded;
    coded.reserve(coded_size(bits.size()));
    unsigned int state = 0;

    for (std::size_t i = 0; i < bits.size(); i++) {
        const unsigned int window = (static_cast<unsigned int>(bits[i] & 1) << 6) | state;

        if (SEND_A[i % 3]) coded.push_back(output_a(window));
        if (SEND_B[i % 3]) coded.push_back(output_b(window));
        state = window >> 1;
    }
    return coded;
}

/**
 * @brief Viterbi: find the bits whose code is the closest to what was received.
 */
std::vector<uint8_t> ConvCode::decode(const std::vector<float>& soft_bits) {
    if (soft_bits.size() % 4 != 0) {
        throw std::invalid_argument("ConvCode: the number of soft bits must be a multiple of 4");
    }

    const std::size_t size = soft_bits.size() / 4 * 3;

    // Score of the best path that ends in each state. The encoder starts at 0
    std::array<float, STATES> scores;
    scores.fill(-std::numeric_limits<float>::infinity());
    scores[0] = 0.0f;

    std::vector<uint64_t> choices(size, 0); // which of the 2 previous states was the best, 1 bit per state
    std::size_t next = 0;

    for (std::size_t i = 0; i < size; i++) {
        // A bit that was not sent says nothing: 0
        const float soft_a = SEND_A[i % 3] ? soft_bits[next++] : 0.0f;
        const float soft_b = SEND_B[i % 3] ? soft_bits[next++] : 0.0f;

        std::array<float, STATES> new_scores;
        for (unsigned int state = 0; state < STATES; state++) {
            float best = 0.0f;

            for (unsigned int last = 0; last < 2; last++) {
                const unsigned int window = (state << 1) | last;
                const float score = scores[window % STATES]
                    + (output_a(window) ? -soft_a : soft_a) + (output_b(window) ? -soft_b : soft_b);

                if (last == 0 || score > best) {
                    best = score;
                    choices[i] = (choices[i] & ~(uint64_t{1} << state)) | (uint64_t{last} << state);
                }
            }
            new_scores[state] = best;
        }
        scores = new_scores;
    }

    // Follow the best path backwards. The tail brings the encoder back to 0
    std::vector<uint8_t> bits(size);
    unsigned int state = 0;

    for (std::size_t i = size; i-- > 0;) {
        bits[i] = static_cast<uint8_t>(state >> 5);
        state = ((state << 1) | static_cast<unsigned int>((choices[i] >> state) & 1)) % STATES;
    }
    return bits;
}
