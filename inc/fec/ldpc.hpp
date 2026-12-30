#pragma once

#include <cstddef>
#include <cstdint>
#include <random>
#include <vector>

#include "fec/fec.hpp"
#include "signal/matrix.hpp"

/**
 * @class LDPC
 * @brief Low-density parity-check code, decoded with belief propagation (min-sum).
 *
 * Each row of H is a check: the XOR of its bits must be 0. A block is made of
 * the data bits, then the parity bits.
 */
class LDPC : public Fec {
	public:
		// Use this H, with one row per check. Its columns are reordered to put the data first
		explicit LDPC(const Matrix<uint8_t>& H);

		// Build a regular H: d_v checks for each bit, about d_c bits in each check.
		// Same numbers = same code, so TX and RX can be two different programs
		LDPC(std::size_t n_code, std::size_t d_v, std::size_t d_c);

		// Irregular code: some data bits are in many checks, so they are repaired first and help the
		// others, which are in 3 checks. The parity bits are in 2. Better than a regular code
		struct Irregular {
			std::size_t data;          // bits
			std::size_t checks;        // as many as the parity bits
			std::size_t strong;        // data bits in many checks
			std::size_t strong_checks; // how many
			float scale = 0.8f;        // see MIN_SUM_SCALE. Closer to 1 when the checks have few bits
		};
		explicit LDPC(const Irregular& shape);

		// Data can be longer than one block. The last block is filled with zeros
		Frame encode(const Frame& to_encode) const override;
		Frame decode(const std::vector<float>& soft_bits) const override;

		std::size_t block_bits() const { return n_code; }
		std::size_t data_bits() const { return n_code - n_checks; } // in each block

	private:
		// Which bits are in which checks
		struct Graph {
			explicit Graph(std::size_t n_checks) : bits_of(n_checks) {}
			void add_bits(std::size_t count, std::size_t d_v, uint32_t max_steps);

			std::vector<std::vector<uint32_t>> bits_of;   // for each check
			std::vector<std::vector<uint32_t>> checks_of; // for each bit
			std::minstd_rand random{1};                   // gives the same numbers on every computer
		};

		static Matrix<uint8_t> make_H(std::size_t n_code, std::size_t d_v, std::size_t d_c);

		void decode_block(std::vector<float>& soft_bits) const;
		bool all_checks_good(const std::vector<float>& soft_bits) const;

		std::size_t n_code, n_checks;
		bool chained = false; // see the irregular constructor
		float scale;

		// H without its zeros: the bits of check c are check_bits[check_start[c]] to check_bits[check_start[c + 1] - 1]
		std::vector<uint32_t> check_bits;
		std::vector<std::size_t> check_start;

		// For each parity bit, the data bits to XOR. 64 bits are packed in each word
		std::vector<std::vector<uint64_t>> parity_rows;
};
