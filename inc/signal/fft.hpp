#pragma once

#include <complex>
#include <vector>

// Fast Fourier transform, in place. The size must be a power of 2
void fft(std::vector<std::complex<float>>& data);

// Opposite of fft(): gives the same values back
void inverse_fft(std::vector<std::complex<float>>& data);
