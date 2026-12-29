#include "signal/upconverter.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

/**
 * @throws std::invalid_argument if the carrier is not between 0 and 0.5.
 */
Upconverter::Upconverter(double carrier_frequency) : carrier(carrier_frequency) {
    if (!(carrier > 0 && carrier < 0.5)) {
        throw std::invalid_argument("Carrier must be between 0 and half of the sample rate");
    }
}

std::vector<float> Upconverter::convert(const IQ& block, std::size_t length) {
    pending.resize(std::max({pending.size(), block.getsize(), length}));

    for (std::size_t i = 0; i < block.getsize(); i++) {
        pending[i] += block.get_iq(i);
    }

    return take(length);
}

std::vector<float> Upconverter::finish() {
    return take(pending.size());
}

// Move the first samples to the carrier frequency, and remove them
std::vector<float> Upconverter::take(std::size_t count) {
    std::vector<float> sound(count);

    for (std::size_t i = 0; i < count; i++) {
        const double angle = 2 * std::numbers::pi * phase;
        sound[i] = LEVEL * (pending[i].real() * static_cast<float>(std::cos(angle)) - pending[i].imag() * static_cast<float>(std::sin(angle)));
        phase = std::fmod(phase + carrier, 1.0);
    }

    pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(count));
    return sound;
}
