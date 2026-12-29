#include "signal/pulse_shaper.hpp"
#include "signal/spectrum.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <cstdio>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define CHECK_INVALID(expr) \
    do { \
        bool threw = false; \
        try { (void)(expr); } catch (const std::invalid_argument&) { threw = true; } \
        if (!threw) { std::printf("FAIL line %d: %s did not throw\n", __LINE__, #expr); failures++; } \
    } while (0)

using Samples = std::vector<std::complex<float>>;

static double energy(const IQ& signal) {
    double sum = 0;
    for (std::size_t i = 0; i < signal.getsize(); i++) sum += std::norm(signal.get_iq(i));
    return sum;
}

int main() {
    std::mt19937 rng(1);

    // One pulse has an energy of 1 and is symmetric
    const PulseShaper shaper;
    const IQ pulse = shaper.shape(IQ(Samples{{1, 0}}));
    CHECK(std::abs(energy(pulse) - 1) < 1e-4);
    bool symmetric = true;
    for (std::size_t i = 0; i < pulse.getsize(); i++) {
        symmetric &= std::abs(pulse.get_iq(i) - pulse.get_iq(pulse.getsize() - 1 - i)) < 1e-6f;
    }
    CHECK(symmetric);

    // Symbols come back. The error must stay well below 0.019, the margin of 4096-QAM
    Samples values(5000);
    for (auto& value : values) value = {rng() % 2 ? 0.7f : -0.7f, rng() % 2 ? 0.7f : -0.7f};
    const IQ symbols(values);
    const IQ samples = shaper.shape(symbols);
    const IQ back = shaper.unshape(samples);
    CHECK(back.getsize() == symbols.getsize());
    float worst = 0;
    for (std::size_t i = 0; i < back.getsize(); i++) worst = std::max(worst, std::abs(back.get_iq(i) - symbols.get_iq(i)));
    std::printf("Worst error after shaping and back: %.5f\n", worst);
    CHECK(worst < 0.01f);

    CHECK(shaper.shape(IQ()).getsize() == 0);
    CHECK(shaper.unshape(IQ()).getsize() == 0);
    CHECK(shaper.unshape(IQ(10)).getsize() == 0); // too short for one symbol

    // Spectrum of the shaped signal: flat inside its band, almost nothing outside
    const std::vector<float> band = power_spectrum(samples, 256);
    const double edge = (1 + PulseShaper::ROLLOFF) / 2 / PulseShaper::SAMPLES_PER_SYMBOL;
    bool inside = true;
    bool outside = true;
    for (std::size_t i = 0; i < 256; i++) {
        double frequency = std::abs(static_cast<double>(i) / 256 - 0.5);
        if (frequency < 0.08) inside &= band[i] > 0.5f && band[i] < 1.6f;
        if (frequency > edge + 0.02) outside &= band[i] < 1e-3f; // -30 dB
    }
    CHECK(inside);
    CHECK(outside);

    // A pure tone at +1/8 of the sample rate gives one peak, on the right side
    Samples tone(1024);
    for (std::size_t i = 0; i < tone.size(); i++) tone[i] = std::polar(1.0f, std::numbers::pi_v<float> / 4 * static_cast<float>(i % 8));
    const std::vector<float> peak = power_spectrum(IQ(tone), 64);
    CHECK(std::max_element(peak.begin(), peak.end()) - peak.begin() == 32 + 8);
    CHECK(peak[20] < 1e-6f);

    // White noise with a power of 1 gives 1 everywhere
    std::normal_distribution<float> gauss(0, std::sqrt(0.5f));
    Samples noise(100000);
    for (auto& value : noise) value = {gauss(rng), gauss(rng)};
    bool flat = true;
    for (float value : power_spectrum(IQ(noise), 64)) flat &= value > 0.8f && value < 1.2f;
    CHECK(flat);

    // Too short: zeros. Wrong sizes throw
    CHECK(power_spectrum(IQ(10), 16) == std::vector<float>(16));
    for (std::size_t size : {0, 1, 100}) CHECK_INVALID(power_spectrum(IQ(10), size));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
