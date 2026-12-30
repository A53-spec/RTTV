#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "fec/fec.hpp"

/*
 * LDPC codes with a very low rate: only 1 bit of data in 50 or 100 bits sent. They still work when
 * the noise is 60 times stronger than the signal. Made for quantum key distribution (CV-QKD).
 *
 * From "Low Rate Protograph-Based LDPC Codes for Continuous Variable Quantum Key Distribution",
 * K. Gümüş and L. Schmalen, 2021: https://arxiv.org/abs/2107.06242
 */

/**
 * A protograph is a very small code, copied many times. Then the copies are mixed together.
 *
 * This one has two core bits, A and B. The first check is on 3 A and 2 B. Each other check is on a
 * few core bits, and has its own parity bit. Many of these checks are the same: they have a type.
 */
struct Protograph {
	struct CheckType {
		std::size_t count; // checks of this type
		std::size_t a, b;  // connections to A and to B
	};
	std::vector<CheckType> types;
};

// The best ones found by the authors. 1/50 is in figure 7, 1/100 in their source code
extern const Protograph PROTOGRAPH_1_50;
extern const Protograph PROTOGRAPH_1_100;

/**
 * @class ProtographLDPC
 * @brief LDPC code made from a protograph, decoded with the exact belief propagation (sum-product).
 *
 * A block is: bits A, bits B, then the parity bits.
 */
class ProtographLDPC : public Fec {
	public:
		// copies: of the protograph, a multiple of 8. It is also the number of data bits in a block.
		// Longer blocks are better: the authors use 20 000 copies for 1/50 and 10 000 for 1/100
		ProtographLDPC(const Protograph& protograph, std::size_t copies);

		// Data can be longer than one block. The last block is filled with zeros
		Frame encode(const Frame& to_encode) const override;

		// Here the size of the soft bits is important: log(chance of 0 / chance of 1). When +1 and
		// -1 are sent, it is 2 * received / noise power
		Frame decode(const std::vector<float>& soft_bits) const override;

		std::size_t data_bits() const { return copies; }                        // in each block
		std::size_t block_bits() const { return (rows.size() + 1) * copies; }
		std::size_t short_loops() const { return loops; }                       // that could not be removed

	private:
		// All the copies of one check of the protograph
		struct Row {
			std::size_t edges;          // core bits in each check
			std::vector<uint32_t> bits; // bit of the connection e of the copy i: bits[e * copies + i]
		};

		void connect(const Protograph& protograph);
		std::vector<bool> decode_block(const float* soft_bits) const; // gives the core bits
		void update_row(const Row& row, const float* parity, std::vector<float>& messages, std::vector<float>& core) const;
		bool first_checks_good(const std::vector<float>& core) const;

		std::size_t copies;
		std::size_t loops = 0;
		std::vector<Row> rows; // the first one has no parity bit
};
