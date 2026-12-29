#pragma once

#include <cstddef>
#include <vector>

/**
 * @class LFSR
 * @brief Linear feedback shift register: generates a pseudo-random bit sequence.
 *
 * Taps are positions in the register, starting at 0. Tap t is the term x^(t+1)
 * of the polynomial: {13, 14} is 1 + x^14 + x^15.
 */
class LFSR {
    public:
        // Constructor taking size, taps and seed. Throws std::invalid_argument if they are not valid
        LFSR(std::size_t lfsr_size, const std::vector<std::size_t>& taps, const std::vector<bool>& seed_bits);

        void setPolynomial(const std::vector<std::size_t>& taps);
        void setSeed(const std::vector<bool>& seed_bits);

        // Generate one bit & clock the register
        bool step();

        // Generate N bits
        std::vector<bool> generate(std::size_t n);

        std::size_t size() const;
    private:
        std::vector<std::size_t> taps; // tap positions
        std::vector<bool> state;       // shift register bits
};