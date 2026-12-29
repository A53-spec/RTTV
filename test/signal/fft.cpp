#include "signal/fft.hpp"
#include <cmath>
#include <cstdio>
#include <numbers>
#include <random>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

using Samples = std::vector<std::complex<float>>;

int main() {
    // A tone gives a single frequency
    Samples tone(64);
    for (std::size_t i = 0; i < 64; i++) tone[i] = std::polar(1.0f, 2 * std::numbers::pi_v<float> * 5 * static_cast<float>(i) / 64);
    fft(tone);
    for (std::size_t i = 0; i < 64; i++) CHECK(std::abs(tone[i] - std::complex<float>(i == 5 ? 64 : 0)) < 1e-3f);

    // Both directions give the values back
    std::mt19937 rng(1);
    std::normal_distribution<float> random(0, 1);
    for (std::size_t size : {1, 2, 256, 2048, 256, 16384}) {
        Samples data(size);
        for (auto& value : data) value = {random(rng), random(rng)};
        Samples copy = data;
        fft(copy);
        inverse_fft(copy);
        for (std::size_t i = 0; i < size; i++) CHECK(std::abs(copy[i] - data[i]) < 1e-4f);
    }

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
