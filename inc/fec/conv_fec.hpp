#pragma once

#include "fec/fec.hpp"

/**
 * @class ConvFec
 * @brief Uses the ConvCode on frames: packs the bits in bytes, and adds the zeros it needs at the end.
 */
class ConvFec : public Fec {
	public:
		Frame encode(const Frame& to_encode) const override;
		Frame decode(const std::vector<float>& soft_bits) const override;
};
