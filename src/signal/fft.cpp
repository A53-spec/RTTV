#include "signal/fft.hpp"

#include <cmath>
#include <numbers>
#include <utility>

void fft(std::vector<std::complex<float>>& data) {
    const std::size_t size = data.size();

    // The rotations are always the same: compute them once. Those of a length start at length / 2
    static thread_local std::vector<std::complex<float>> rotations(1);
    for (std::size_t half = rotations.size(); half < size; half *= 2) {
        for (std::size_t i = 0; i < half; i++) {
            rotations.push_back(std::complex<float>(std::polar(1.0, -std::numbers::pi * static_cast<double>(i) / static_cast<double>(half))));
        }
    }

    // Reorder: swap each index with its bits reversed
    for (std::size_t i = 1, j = 0; i < size; i++) {
        std::size_t bit = size / 2;
        for (; j & bit; bit /= 2) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(data[i], data[j]);
    }

    for (std::size_t length = 2; length <= size; length *= 2) {
        const std::complex<float>* rotation = &rotations[length / 2];
        for (std::size_t start = 0; start < size; start += length) {
            for (std::size_t i = 0; i < length / 2; i++) {
                const std::complex<float> r = rotation[i];
                const std::complex<float> a = data[start + i];
                const std::complex<float> c = data[start + i + length / 2];
                const std::complex<float> b(c.real() * r.real() - c.imag() * r.imag(), c.real() * r.imag() + c.imag() * r.real());
                data[start + i] = a + b;
                data[start + i + length / 2] = a - b;
            }
        }
    }
}

void inverse_fft(std::vector<std::complex<float>>& data) {
    for (auto& value : data) value = std::conj(value);
    fft(data);
    for (auto& value : data) value = std::conj(value) / static_cast<float>(data.size());
}
