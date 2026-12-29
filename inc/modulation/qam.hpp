/**
 * @file qam.hpp
 * @brief Definition of the QAM class.
 *
 * This class provides methods to modulate and demodulate signals
 * using MQAM with a configurable modulation order.
 */
#pragma once

#include <algorithm>

#include "signal/frame.hpp"
#include "signal/iq.hpp"
#include "modulation/modulation.hpp"

/**
 * @class QAM
 * @brief Quadrature Amplitude Modulation (QAM) encoder and decoder.
 *
 * The QAM class can modulate digital data (Frames) into IQ signals
 * using MQAM and demodulate IQ signals back into Frames.
 */
class QAM : public Modulation {
    public:
		QAM(unsigned int mod_order);
		~QAM();

		IQ modulate(const Frames& signal);
		Frames demodulate(const IQ& signal, std::size_t frame_size);
		std::vector<float> soft_demodulate(const IQ& signal, const std::vector<float>& weights = {}) const;
	
		unsigned int get_order() const;
		std::complex<float> nearest(std::complex<float> symbol) const;
	private:
		void mqam_set_order(unsigned int order);

		void soft_axis(float value, float* soft_bits) const;
		unsigned int nearest_level(float value) const;
		unsigned int get_symbol_index(float I, float Q) const;
	
		// Variables
		std::vector<float> values_I;    // Vector of in-phase (I) values for the constellation
		std::vector<float> values_Q;    // Vector of quadrature (Q) values for the constellation

		unsigned int k;                 // number of bits for each symbol
		unsigned int modulation_order;  // Total number of symbols in the QAM constellation
		unsigned int root;              // Number of levels on each axis
		float scale;                    // Half the distance between two neighbouring levels
};