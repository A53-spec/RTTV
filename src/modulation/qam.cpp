#include "modulation/qam.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

/**
 * @brief Construct a QAM object with a specific modulation order.
 * @param mod_order Modulation order (e.g., 16 for 16-QAM). Must be a power of 4.
 * @throws std::invalid_argument if mod_order is not valid.
 *
 * Initializes internal symbol maps and sets the modulation order.
 */
QAM::QAM(unsigned int mod_order) : k(0), modulation_order(0), root(0), scale(0) {
	mqam_set_order(mod_order);
}

/**
* @brief Destructor.
*/
QAM::~QAM() {}

/**
* @brief Modulate a sequence of frames into an IQ signal.
* @param signal Input digital frames to modulate.
* @return IQ object containing the modulated complex samples.
*
* If the number of bits is not a multiple of the bits per symbol,
* the last symbol is padded with zeros.
*/
IQ QAM::modulate(const Frames& signal) {
	std::size_t num_bytes = 0;

	for (const auto& frame : signal) {
		num_bytes += frame.getsize();
	}

	// Rounded up: the last symbol can be incomplete
	IQ symbols((num_bytes * 8 + k - 1) / k);

	std::size_t symbol = 0;
	uint32_t bits = 0;          // bits waiting to be sent, the oldest on the left
	unsigned int num_bits = 0;  // how many there are

	for (const auto& frame : signal) {
		const uint8_t* data = frame.data();

		for (std::size_t i = 0; i < frame.getsize(); ++i) {
			bits = (bits << 8) | data[i];
			num_bits += 8;

			while (num_bits >= k) {
				num_bits -= k;
				unsigned int index = (bits >> num_bits) & (modulation_order - 1);
				symbols.set_iq(symbol++, values_I[index], values_Q[index]);
			}
		}
	}

	// Pad with zeros so the last symbol is complete
	if (num_bits > 0) {
		unsigned int index = (bits << (k - num_bits)) & (modulation_order - 1);
		symbols.set_iq(symbol, values_I[index], values_Q[index]);
	}

	return symbols;
}

/**
* @brief Demodulate an IQ signal into digital frames.
* @param signal IQ signal to demodulate.
* @param frame_size Number of bytes per frame.
* @return Frames object containing demodulated digital data.
* @throws std::invalid_argument if frame_size is 0.
*/
Frames QAM::demodulate(const IQ& signal, std::size_t frame_size) {
	if (frame_size == 0) {
		throw std::invalid_argument("QAM frame size must be greater than 0");
	}

	// Whole bytes only: the bits left at the end are padding
	std::size_t bytes_left = signal.getsize() * k / 8;

	Frames frames;
	frames.reserve((bytes_left + frame_size - 1) / frame_size);

	std::size_t symbol = 0;
	uint32_t bits = 0;          // received bits not yet in a byte, the oldest on the left
	unsigned int num_bits = 0;  // how many there are

	while (bytes_left > 0) {
		Frame frame(std::min(frame_size, bytes_left));
		uint8_t* data = frame.data();

		for (std::size_t i = 0; i < frame.getsize(); ++i) {
			while (num_bits < 8) {
				std::complex<float> iq = signal.get_iq(symbol++);
				bits = (bits << k) | get_symbol_index(iq.real(), iq.imag());
				num_bits += k;
			}

			num_bits -= 8;
			data[i] = static_cast<uint8_t>(bits >> num_bits);
		}

		bytes_left -= frame.getsize();
		frames.push_back(std::move(frame));
	}

	return frames;
}

/**
* @brief Soft bits of one axis, the first bit sent first.
*
* For each bit: distance to the closest level where it is 1, minus distance to the
* closest level where it is 0 (squared, for a grid with a spacing of 2).
*/
void QAM::soft_axis(float value, float* soft_bits) const {
	const unsigned int num_bits = k / 2;
	const float position = value / scale + static_cast<float>(root - 1);
	float closest[2][16];
	std::fill(&closest[0][0], &closest[0][0] + 32, std::numeric_limits<float>::max());

	for (unsigned int level = 0; level < root; level++) {
		const unsigned int gray = level ^ (level >> 1);
		const float difference = position - 2.0f * static_cast<float>(level);
		const float distance = difference * difference;

		for (unsigned int i = 0; i < num_bits; i++) {
			float& best = closest[(gray >> (num_bits - 1 - i)) & 1][i];
			best = std::min(best, distance);
		}
	}

	for (unsigned int i = 0; i < num_bits; i++) soft_bits[i] = closest[1][i] - closest[0][i];
}

/**
* @brief Demodulate an IQ signal into soft bits, for the error correction.
* @return 8 values for each whole byte received, in the order of Frame::getbit().
* @throws std::invalid_argument if there are weights, but not one per symbol.
*/
std::vector<float> QAM::soft_demodulate(const IQ& signal, const std::vector<float>& weights) const {
	if (!weights.empty() && weights.size() != signal.getsize()) {
		throw std::invalid_argument("QAM needs one weight per symbol");
	}

	std::vector<float> sent(signal.getsize() * k); // in the order of the symbols

	for (std::size_t i = 0; i < signal.getsize(); i++) {
		const std::complex<float> iq = signal.get_iq(i);
		soft_axis(iq.imag(), &sent[i * k]);
		soft_axis(iq.real(), &sent[i * k + k / 2]);

		if (!weights.empty()) {
			for (std::size_t bit = i * k; bit < (i + 1) * k; bit++) sent[bit] *= weights[i];
		}
	}

	// The left bit of each byte is sent first, but it is bit 7 of the frame
	std::vector<float> result(sent.size() / 8 * 8);
	for (std::size_t i = 0; i < result.size(); i++) result[i / 8 * 8 + 7 - i % 8] = sent[i];
	return result;
}

/**
* @brief Get the modulation order.
* @return The modulation order (e.g., 16 for 16-QAM).
*/
unsigned int QAM::get_order() const {return modulation_order;}

/**
* @brief Set up a Gray-coded square QAM symbol map.
* @param order Number of symbols in the constellation (4, 16, 64, 256...).
* @throws std::invalid_argument if order is not a power of 4, at least 4.
*
* The upper half of the symbol bits selects Q and the lower half selects I.
* Neighbouring points differ by one bit. Average power is normalized to 1.
*/
void QAM::mqam_set_order(unsigned int order) {
	root = static_cast<unsigned int>(std::sqrt(order));

	if (order < 4 || root * root != order || (order & (order - 1)) != 0) {
		throw std::invalid_argument("QAM order must be a power of 4, at least 4 (got " + std::to_string(order) + ")");
	}

	modulation_order = order;
	k = static_cast<unsigned int>(std::log2(order));

	values_I.resize(order);
	values_Q.resize(order);

	// Average power of the levels -(root-1), ..., +(root-1) on both axes is 2(M-1)/3
	scale = std::sqrt(3.0f / (2.0f * static_cast<float>(order - 1)));

	for (unsigned int i = 0; i < root; i++) {
		for (unsigned int j = 0; j < root; j++) {
			// Gray code on each axis
			unsigned int index = (i ^ (i >> 1)) * root + (j ^ (j >> 1));

			values_I[index] = scale * (2.0f * static_cast<float>(j) - static_cast<float>(root - 1));
			values_Q[index] = scale * (2.0f * static_cast<float>(i) - static_cast<float>(root - 1));
		}
	}
}

/**
* @brief Gray code of the level closest to a value, on one axis.
* @param value I or Q component.
* @return Gray code of the level. Values outside the constellation use the outer level.
*/
unsigned int QAM::nearest_level(float value) const {
	// Levels are evenly spaced, so this is 0 for the first one, 1 for the second...
	float position = (value / scale + static_cast<float>(root - 1)) * 0.5f;
	unsigned int level = 0;

	if (position >= static_cast<float>(root - 1)) {
		level = root - 1;
	} else if (position > 0.0f) {
		level = static_cast<unsigned int>(position + 0.5f);
	}

	return level ^ (level >> 1);
}

/**
* @brief Determine the symbol index corresponding to an IQ point.
* @param I In-phase component.
* @param Q Quadrature component.
* @return Index of the nearest constellation point.
*/
unsigned int QAM::get_symbol_index(float I, float Q) const {
	return nearest_level(Q) * root + nearest_level(I);
}

/**
 * @brief Constellation point closest to a received symbol.
 */
std::complex<float> QAM::nearest(std::complex<float> symbol) const {
    unsigned int index = get_symbol_index(symbol.real(), symbol.imag());
    return {values_I[index], values_Q[index]};
}
