#include "ofdm/ofdm.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <numeric>
#include <random>
#include <stdexcept>
#include <utility>

static const double MAX_BANDWIDTH = 4500; // Hz. The OFDM samples cannot hold much more
static const double MARGIN = 300;         // Hz that the filter needs on each side

// --- Settings ---

double OfdmSettings::spacing() const { return static_cast<double>(OfdmPlan::RATE) / static_cast<double>(fft_size); }

double OfdmSettings::bandwidth() const { return static_cast<double>(carriers) * spacing(); }

std::size_t OfdmSettings::block_symbols() const {
    // About 4 seconds, with enough room for the longest packet (QPSK, LDPC 1/4)
    const std::size_t longest = 3600;
    const std::size_t data_carriers = carriers - pilots;
    return std::max({24000 / (fft_size + fft_size / 4), std::size_t{8}, (longest + data_carriers - 1) / data_carriers});
}

double OfdmSettings::block_time() const {
    const std::size_t prefix = fft_size / 4;
    return static_cast<double>(prefix + 2 * fft_size + block_symbols() * (prefix + fft_size)) / static_cast<double>(OfdmPlan::RATE);
}

std::size_t OfdmSettings::max_carriers() const { return static_cast<std::size_t>(MAX_BANDWIDTH / spacing()); }

OfdmSettings OfdmSettings::limited() const {
    OfdmSettings result = *this;
    result.fft_size = std::bit_floor(std::clamp<std::size_t>(fft_size, 128, 4096));
    result.carriers = std::clamp<std::size_t>(carriers, 16, result.max_carriers());
    result.pilots = std::clamp<std::size_t>(pilots, 4, result.carriers / 3);

    const double lowest = result.bandwidth() / 2 + MARGIN;
    result.center = std::clamp(center, lowest, OfdmPlan::SOUND_RATE / 2 - lowest);
    return result;
}

// --- Plan ---

static std::vector<float> make_filter(double bandwidth) {
    // Shifting the sound by the center frequency leaves a mirror of the signal, at least
    // 2 x MARGIN further than its edge. The filter stops it
    const int half = 144;
    const double cutoff = (bandwidth / 2 + MARGIN) / OfdmPlan::SOUND_RATE;
    const double shape = 5.65; // of the Kaiser window: removes 60 dB
    std::vector<float> filter;
    double sum = 0;

    for (int i = -half; i <= half; i++) {
        const double x = 2 * cutoff * i;
        const double sinc = i == 0 ? 1 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x);
        const double place = static_cast<double>(i) / half;
        const double window = std::cyl_bessel_i(0, shape * std::sqrt(1 - place * place));
        filter.push_back(static_cast<float>(sinc * window));
        sum += sinc * window;
    }
    for (float& value : filter) value /= static_cast<float>(sum);
    return filter;
}

OfdmPlan::OfdmPlan(const OfdmSettings& chosen) : settings(chosen) {
    if (settings != settings.limited()) throw std::invalid_argument("These OFDM settings do not work together");

    const std::size_t carriers = settings.carriers;
    prefix = settings.fft_size / 4;
    symbol = prefix + settings.fft_size;
    training_size = prefix + 2 * settings.fft_size;
    block_symbols = settings.block_symbols();

    // Pilots at a regular distance
    is_pilot.resize(carriers);
    for (std::size_t i = 0; i < settings.pilots; i++) is_pilot[(2 * i + 1) * carriers / (2 * settings.pilots)] = true;

    // Jump by a step that has no common divisor with the count: every carrier is used once
    std::vector<std::size_t> left;
    for (std::size_t i = 0; i < carriers; i++) {
        if (!is_pilot[i]) left.push_back(i);
    }
    std::size_t step = left.size() / 5 + 1;
    while (std::gcd(step, left.size()) != 1) step++;
    for (std::size_t i = 0; i < left.size(); i++) data_carriers.push_back(left[i * step % left.size()]);

    // Random order. std::shuffle can be different on another computer
    for (std::size_t i = 0; i < block_symbols * data_carriers.size(); i++) block_order.push_back(i);
    std::mt19937 rng(1);
    for (std::size_t i = block_order.size() - 1; i > 0; i--) std::swap(block_order[i], block_order[rng() % (i + 1)]);

    // These phases give a sound without high peaks, so it can be louder than the data
    for (std::size_t i = 0; i < carriers; i++) {
        const float angle = std::numbers::pi_v<float> * static_cast<float>(i * i % (2 * carriers)) / static_cast<float>(carriers);
        training.push_back(std::polar(std::numbers::sqrt2_v<float>, angle));
    }

    rate_filter = make_filter(settings.bandwidth());
}

float OfdmPlan::random_sign(std::size_t symbol_index, std::size_t carrier) const {
    static const auto signs = [] {
        std::mt19937 rng(1);
        std::vector<float> result(8191);
        for (float& value : result) value = rng() & 1 ? 1.0f : -1.0f;
        return result;
    }();
    return signs[(symbol_index * settings.carriers + carrier) % signs.size()];
}
