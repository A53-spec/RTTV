#include "signal/LFSR.hpp"

#include <algorithm>
#include <stdexcept>

LFSR::LFSR(std::size_t lfsr_size, const std::vector<std::size_t>& lfsr_taps, const std::vector<bool>& seed_bits) : state(lfsr_size) {
    setPolynomial(lfsr_taps);
    setSeed(seed_bits);
}

void LFSR::setPolynomial(const std::vector<std::size_t>& new_taps) {
    if (new_taps.empty()) {
        throw std::invalid_argument("LFSR taps cannot be empty");
    }

    for (auto t : new_taps) {
        if (t >= state.size()) {
            throw std::invalid_argument("LFSR tap is outside the register");
        }
    }

    taps = new_taps;
}

void LFSR::setSeed(const std::vector<bool>& seed_bits) {
    if (seed_bits.size() != state.size()) {
        throw std::invalid_argument("LFSR seed size must match the register size");
    }

    // With only zeros, the register would output zeros forever
    if (std::find(seed_bits.begin(), seed_bits.end(), true) == seed_bits.end()) {
        throw std::invalid_argument("LFSR seed cannot be all zeros");
    }

    state = seed_bits;
}

bool LFSR::step() {
    bool feedback = false;

    for (auto t : taps) {
        feedback ^= state[t];
    }

    bool out = state.back();

    // Shift right
    for (std::size_t i = state.size() - 1; i > 0; --i) {
        state[i] = state[i - 1];
    }

    state[0] = feedback;

    return out;
}

std::vector<bool> LFSR::generate(std::size_t n) {
    std::vector<bool> bits;
    bits.reserve(n);

    for (std::size_t i = 0; i < n; i++) {
        bits.push_back(step());
    }
    return bits;
}

std::size_t LFSR::size() const {
    return state.size();
}