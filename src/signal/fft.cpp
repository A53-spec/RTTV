#include "signal/fft.hpp"

#include <cmath>
#include <numbers>
#include <utility>

void fft(std::vector<std::complex<float>>& data) {
    const std::size_t size = data.size();

    // Reorder: swap each index with its bits reversed
    for (std::size_t i = 1, j = 0; i < size; i++) {
        std::size_t bit = size / 2;
        for (; j & bit; bit /= 2) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(data[i], data[j]);
    }

    for (std::size_t length = 2; length <= size; length *= 2) {
        for (std::size_t i = 0; i < length / 2; i++) {
            float angle = -2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(length);
            std::complex<float> rotation = std::polar(1.0f, angle);

            for (std::size_t start = i; start < size; start += length) {
                std::complex<float> a = data[start];
                std::complex<float> b = data[start + length / 2] * rotation;
                data[start] = a + b;
                data[start + length / 2] = a - b;
            }
        }
    }
}

void inverse_fft(std::vector<std::complex<float>>& data) {
    for (auto& value : data) value = std::conj(value);
    fft(data);
    for (auto& value : data) value = std::conj(value) / static_cast<float>(data.size());
}
