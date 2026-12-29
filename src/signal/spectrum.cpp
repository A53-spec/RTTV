#include "signal/spectrum.hpp"

#include "signal/fft.hpp"

#include <bit>
#include <cmath>
#include <numbers>
#include <stdexcept>

using Samples = std::vector<std::complex<float>>;

std::vector<float> power_spectrum(const IQ& signal, std::size_t size) {
    if (size < 2 || !std::has_single_bit(size)) {
        throw std::invalid_argument("Spectrum size must be a power of 2, at least 2");
    }

    // Hann window: hides the cuts at both ends of each block
    std::vector<float> window(size);
    float window_energy = 0;
    for (std::size_t i = 0; i < size; i++) {
        window[i] = 0.5f - 0.5f * std::cos(2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(size));
        window_energy += window[i] * window[i];
    }

    // Average over blocks that overlap by half
    std::vector<float> power(size);
    Samples block(size);
    std::size_t blocks = 0;

    for (std::size_t start = 0; start + size <= signal.getsize(); start += size / 2) {
        for (std::size_t i = 0; i < size; i++) block[i] = signal.get_iq(start + i) * window[i];
        fft(block);

        // The FFT starts at frequency 0: move it to the middle
        for (std::size_t i = 0; i < size; i++) power[(i + size / 2) % size] += std::norm(block[i]);
        blocks++;
    }

    if (blocks > 0) {
        for (float& value : power) value /= window_energy * static_cast<float>(blocks);
    }

    return power;
}
