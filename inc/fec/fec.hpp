#pragma once

#include <vector>

#include "signal/frame.hpp"

/**
 * @class Fec
 * @brief Error correction: adds bits before sending, uses them to repair the errors.
 */
class Fec {
	public:
		virtual ~Fec() = default;

		virtual Frame encode(const Frame& to_encode) const = 0;

		// Soft bits: positive = 0, negative = 1, close to zero = not sure
		virtual Frame decode(const std::vector<float>& soft_bits) const = 0;
};
