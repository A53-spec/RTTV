#pragma once

#include "signal/iq.hpp"

#include <cstddef>
#include <vector>

/**
 * @brief Average power spectrum of a signal.
 * @param signal Samples to analyse.
 * @param size Number of frequencies, a power of 2.
 * @return Power of each frequency, from -1/2 to +1/2 of the sample rate, with 0 in the
 *         middle. White noise with a power of 1 gives 1 everywhere. All zeros if the
 *         signal has less than size samples.
 * @throws std::invalid_argument if size is not a power of 2, at least 2.
 */
std::vector<float> power_spectrum(const IQ& signal, std::size_t size);
