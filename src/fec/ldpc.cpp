#include "fec/ldpc.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <random>
#include <stdexcept>

static constexpr std::size_t MAX_ITERATIONS = 50;

// Min-sum is a bit too confident, so its messages are made weaker
static constexpr float MIN_SUM_SCALE = 0.8f;

/**
 * @brief Gauss-Jordan elimination, in GF(2).
 * @return The column of the pivot of each row. Pivots are taken from the right.
 */
static std::vector<std::size_t> gauss_jordan(Matrix<uint8_t>& A) {
	std::vector<std::size_t> pivots;

	for (std::size_t col = A.get_cols(); col-- > 0 && pivots.size() < A.get_rows();) {
		const std::size_t pivot = pivots.size();

		std::size_t row = pivot;
		while (row < A.get_rows() && A.get(row, col) == 0) {
			row++;
		}
		if (row == A.get_rows()) {
			continue; // no pivot in this column
		}

		A.swap_rows(pivot, row);
		for (std::size_t other = 0; other < A.get_rows(); other++) {
			if (other != pivot && A.get(other, col) != 0) {
				A.xor_rows(other, pivot);
			}
		}
		pivots.push_back(col);
	}
	return pivots;
}

LDPC::LDPC(std::size_t new_n_code, std::size_t d_v, std::size_t d_c) : LDPC(make_H(new_n_code, d_v, d_c)) {}

LDPC::LDPC(const Matrix<uint8_t>& H) : n_code(H.get_cols()), n_checks(H.get_rows()) {
	if (n_checks == 0 || n_code <= n_checks) {
		throw std::invalid_argument("LDPC: H must have more columns than rows");
	}

	// Each pivot is a bit that can be computed from the others: a parity bit
	Matrix<uint8_t> reduced = H;
	const std::vector<std::size_t> pivots = gauss_jordan(reduced);

	std::vector<bool> is_pivot(n_code, false);
	for (std::size_t col : pivots) {
		is_pivot[col] = true;
	}

	// New order of the columns: data, then parity
	std::vector<std::size_t> order;
	for (std::size_t col = 0; col < n_code; col++) {
		if (!is_pivot[col]) {
			order.push_back(col);
		}
	}

	// If some rows of H are useless, there are a few bits too many: they stay
	// at 0, between the data and the parity
	order.insert(order.end(), pivots.begin(), pivots.end());

	std::vector<uint32_t> new_place(n_code);
	for (std::size_t i = 0; i < n_code; i++) {
		new_place[order[i]] = static_cast<uint32_t>(i);
	}

	check_start.push_back(0);
	for (std::size_t row = 0; row < n_checks; row++) {
		for (std::size_t col = 0; col < n_code; col++) {
			if (H.get(row, col) != 0) {
				check_bits.push_back(new_place[col]);
			}
		}
		check_start.push_back(check_bits.size());
	}

	for (std::size_t row = 0; row < pivots.size(); row++) {
		std::vector<uint64_t> words((data_bits() + 63) / 64, 0);
		for (std::size_t i = 0; i < data_bits(); i++) {
			words[i / 64] |= static_cast<uint64_t>(reduced.get(row, order[i]) & 1) << (i % 64);
		}
		parity_rows.push_back(std::move(words));
	}
}

/**
 * @brief Build H one bit after the other (PEG algorithm).
 *
 * Belief propagation is bad when there are short loops between the bits and the
 * checks: a message comes back quickly and a bit believes itself. So each bit is
 * connected to the checks that are the furthest from it.
 */
Matrix<uint8_t> LDPC::make_H(std::size_t n_code, std::size_t d_v, std::size_t d_c) {
	if (d_v < 2 || d_c <= d_v || n_code == 0 || n_code * d_v % d_c != 0 || n_code * d_v / d_c < d_v) {
		throw std::invalid_argument("LDPC: needs 2 <= d_v < d_c, and d_c must divide n_code * d_v");
	}

	const std::size_t n_checks = n_code * d_v / d_c;
	const std::size_t far = std::numeric_limits<std::size_t>::max();
	Matrix<uint8_t> H(n_checks, n_code);

	std::vector<std::vector<std::size_t>> bits_of(n_checks); // for each check
	std::vector<std::vector<std::size_t>> checks_of(n_code); // for each bit
	std::minstd_rand random(1); // gives the same numbers on every computer

	for (std::size_t bit = 0; bit < n_code; bit++) {
		for (std::size_t edge = 0; edge < d_v; edge++) {
			// Distance from this bit to each check, following the connections
			std::vector<std::size_t> distance(n_checks, far);
			std::vector<bool> seen(n_code, false);
			std::vector<std::size_t> bits = {bit};
			seen[bit] = true;

			for (std::size_t step = 0; !bits.empty(); step++) {
				std::vector<std::size_t> next_bits;
				for (std::size_t b : bits) {
					for (std::size_t check : checks_of[b]) {
						if (distance[check] != far) {
							continue;
						}
						distance[check] = step;
						for (std::size_t next : bits_of[check]) {
							if (!seen[next]) {
								seen[next] = true;
								next_bits.push_back(next);
							}
						}
					}
				}
				bits = std::move(next_bits);
			}

			// Furthest check, then the one with the fewest bits, then a random one
			std::vector<std::size_t> best;
			for (std::size_t check = 0; check < n_checks; check++) {
				if (distance[check] == 0) {
					continue; // already connected
				}
				if (!best.empty()) {
					const std::size_t other = best.front();
					const bool same_distance = distance[check] == distance[other];
					const bool better = distance[check] > distance[other]
						|| (same_distance && bits_of[check].size() < bits_of[other].size());

					if (better) {
						best.clear();
					} else if (!same_distance || bits_of[check].size() > bits_of[other].size()) {
						continue;
					}
				}
				best.push_back(check);
			}

			const std::size_t check = best[random() % best.size()];
			H.set(check, bit, 1);
			bits_of[check].push_back(bit);
			checks_of[bit].push_back(check);
		}
	}
	return H;
}

Frame LDPC::encode(const Frame& to_encode) const {
	const std::size_t total_bits = to_encode.getsize() * 8;
	const std::size_t blocks = (total_bits + data_bits() - 1) / data_bits();

	Frame encoded((blocks * n_code + 7) / 8);
	encoded.fill(0);

	auto write_one = [&](std::size_t place) {
		encoded[place / 8] = static_cast<uint8_t>(encoded[place / 8] | 1 << (place % 8));
	};

	for (std::size_t block = 0; block < blocks; block++) {
		const std::size_t start = block * n_code;
		std::vector<uint64_t> data((data_bits() + 63) / 64, 0);

		for (std::size_t i = 0; i < data_bits() && block * data_bits() + i < total_bits; i++) {
			const std::size_t place = block * data_bits() + i;
			if ((to_encode[place / 8] >> (place % 8)) & 1) {
				data[i / 64] |= uint64_t{1} << (i % 64);
				write_one(start + i);
			}
		}

		// Parity bits, 64 data bits at a time
		const std::size_t parity_start = start + n_code - parity_rows.size();
		for (std::size_t row = 0; row < parity_rows.size(); row++) {
			uint64_t sum = 0;
			for (std::size_t word = 0; word < data.size(); word++) {
				sum ^= data[word] & parity_rows[row][word];
			}
			if (std::popcount(sum) % 2 != 0) {
				write_one(parity_start + row);
			}
		}
	}
	return encoded;
}

bool LDPC::all_checks_good(const std::vector<float>& soft_bits) const {
	for (std::size_t check = 0; check < n_checks; check++) {
		bool sum = false;
		for (std::size_t e = check_start[check]; e < check_start[check + 1]; e++) {
			sum ^= soft_bits[check_bits[e]] < 0.0f;
		}
		if (sum) {
			return false;
		}
	}
	return true;
}

/**
 * @brief Repair the soft bits of one block.
 *
 * Each check tells its bits what they should be, from the other bits. It is as
 * sure as the least sure of them. The next checks use the new values immediately:
 * it needs half the iterations of updating everything at the same time.
 */
void LDPC::decode_block(std::vector<float>& soft_bits) const {
	std::vector<float> messages(check_bits.size(), 0.0f); // last thing each check said to each bit

	for (std::size_t iteration = 0; iteration < MAX_ITERATIONS && !all_checks_good(soft_bits); iteration++) {
		for (std::size_t check = 0; check < n_checks; check++) {
			const std::size_t begin = check_start[check];
			const std::size_t end = check_start[check + 1];

			// The two least sure bits, and the XOR of all of them
			float smallest = std::numeric_limits<float>::max();
			float second = std::numeric_limits<float>::max();
			std::size_t smallest_edge = begin;
			bool sum = false;

			for (std::size_t e = begin; e < end; e++) {
				float& bit = soft_bits[check_bits[e]];
				bit -= messages[e]; // a check must not listen to itself
				sum ^= bit < 0.0f;

				const float size = std::abs(bit);
				if (size < smallest) {
					second = smallest;
					smallest = size;
					smallest_edge = e;
				} else if (size < second) {
					second = size;
				}
			}

			for (std::size_t e = begin; e < end; e++) {
				float& bit = soft_bits[check_bits[e]];
				const float size = MIN_SUM_SCALE * (e == smallest_edge ? second : smallest);

				messages[e] = sum != (bit < 0.0f) ? -size : size;
				bit += messages[e];
			}
		}
	}
}

Frame LDPC::decode(const std::vector<float>& soft_bits) const {
	if (soft_bits.size() % n_code != 0) {
		throw std::invalid_argument("LDPC: the number of soft bits must be a multiple of the block size");
	}

	const std::size_t blocks = soft_bits.size() / n_code;
	Frame decoded((blocks * data_bits() + 7) / 8);
	decoded.fill(0);

	for (std::size_t block = 0; block < blocks; block++) {
		const auto start = soft_bits.begin() + static_cast<std::ptrdiff_t>(block * n_code);
		std::vector<float> bits(start, start + static_cast<std::ptrdiff_t>(n_code));
		decode_block(bits);

		for (std::size_t i = 0; i < data_bits(); i++) {
			const std::size_t place = block * data_bits() + i;
			if (bits[i] < 0.0f) {
				decoded[place / 8] = static_cast<uint8_t>(decoded[place / 8] | 1 << (place % 8));
			}
		}
	}
	return decoded;
}
