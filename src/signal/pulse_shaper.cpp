#include "signal/pulse_shaper.hpp"

#include <cmath>
#include <numbers>

// Length of the filter on each side, in symbols. Longer is more exact but slower
static const int HALF_LENGTH = 12;

// Root raised cosine at time t, in symbols
static double root_raised_cosine(double t) {
    const double pi = std::numbers::pi;
    const double b = PulseShaper::ROLLOFF;

    // The general formula divides by zero at these two times
    if (std::abs(t) < 1e-9) {
        return 1 - b + 4 * b / pi;
    }
    if (std::abs(std::abs(4 * b * t) - 1) < 1e-9) {
        return b / std::sqrt(2.0) * ((1 + 2 / pi) * std::sin(pi / (4 * b)) + (1 - 2 / pi) * std::cos(pi / (4 * b)));
    }

    return (std::sin(pi * t * (1 - b)) + 4 * b * t * std::cos(pi * t * (1 + b))) / (pi * t * (1 - 16 * b * b * t * t));
}

PulseShaper::PulseShaper() {
    const int half = HALF_LENGTH * static_cast<int>(SAMPLES_PER_SYMBOL);
    double energy = 0;

    for (int i = -half; i <= half; i++) {
        double value = root_raised_cosine(static_cast<double>(i) / static_cast<double>(SAMPLES_PER_SYMBOL));
        filter.push_back(static_cast<float>(value));
        energy += value * value;
    }

    for (float& value : filter) {
        value /= static_cast<float>(std::sqrt(energy));
    }
}

/**
 * @brief Turn symbols into samples: each symbol adds one pulse.
 */
IQ PulseShaper::shape(const IQ& symbols) const {
    if (symbols.getsize() == 0) return IQ();

    std::vector<std::complex<float>> samples((symbols.getsize() - 1) * SAMPLES_PER_SYMBOL + filter.size());

    for (std::size_t n = 0; n < symbols.getsize(); n++) {
        const std::complex<float> symbol = symbols.get_iq(n);
        std::complex<float>* out = &samples[n * SAMPLES_PER_SYMBOL];

        for (std::size_t i = 0; i < filter.size(); i++) {
            out[i] += symbol * filter[i];
        }
    }

    return IQ(samples);
}

/**
 * @brief Get the symbols back from samples made by shape().
 */
IQ PulseShaper::unshape(const IQ& samples) const {
    if (samples.getsize() < filter.size()) return IQ();

    std::vector<std::complex<float>> in(samples.getsize());
    for (std::size_t i = 0; i < in.size(); i++) in[i] = samples.get_iq(i);

    IQ symbols((in.size() - filter.size()) / SAMPLES_PER_SYMBOL + 1);

    for (std::size_t n = 0; n < symbols.getsize(); n++) {
        std::complex<float> sum = 0;

        for (std::size_t i = 0; i < filter.size(); i++) {
            sum += in[n * SAMPLES_PER_SYMBOL + i] * filter[i];
        }

        symbols.set_iq(n, sum);
    }

    return symbols;
}
