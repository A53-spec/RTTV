#include "fec/protograph_ldpc.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <random>
#include <stdexcept>

static constexpr std::size_t MAX_ITERATIONS = 250; // the new values are used at once: like 500 in the paper
static constexpr std::size_t MAX_EDGES = 8;        // core bits in one check

const Protograph PROTOGRAPH_1_50 = {{{11, 3, 0}, {4, 3, 1}, {16, 2, 0}, {6, 2, 1}, {8, 4, 0}, {3, 4, 1}}};
const Protograph PROTOGRAPH_1_100 = {{{5, 3, 0}, {17, 3, 1}, {39, 2, 0}, {3, 2, 1}, {30, 4, 0}, {4, 4, 1}}};

ProtographLDPC::ProtographLDPC(const Protograph& protograph, std::size_t new_copies) : copies(new_copies) {
	if (copies < 16 || copies % 8 != 0) {
		throw std::invalid_argument("ProtographLDPC: the number of copies must be a multiple of 8, at least 16");
	}
	for (const Protograph::CheckType& type : protograph.types) {
		if (type.a + type.b == 0 || type.a + type.b > MAX_EDGES) {
			throw std::invalid_argument("ProtographLDPC: a check has no core bit, or too many");
		}
	}
	connect(protograph);
}

/**
 * @brief Mix the copies: each connection goes to the same bit, but in a random copy.
 *
 * When two checks share two bits, there is a short loop: the bits believe themselves. The bits of
 * these checks are exchanged with other copies until there is no loop.
 */
void ProtographLDPC::connect(const Protograph& protograph) {
	std::mt19937 random(1); // gives the same numbers on every computer
	std::vector<std::vector<uint32_t>> neighbours(2 * copies); // core bits that already share a check

	auto add_row = [&](std::size_t a, std::size_t b, bool first) {
		Row row = {a + b, std::vector<uint32_t>((a + b) * copies)};
		auto bit = [&](std::size_t edge, std::size_t copy) -> uint32_t& { return row.bits[edge * copies + copy]; };

		for (std::size_t edge = 0; edge < row.edges; edge++) {
			for (std::size_t copy = 0; copy < copies; copy++) {
				bit(edge, copy) = static_cast<uint32_t>(edge < a ? copy : copies + copy);
			}
			// Bits B of the first row: one long chain, see encode()
			if (first && edge >= a) {
				for (std::size_t copy = 0; copy < copies; copy++) {
					bit(edge, copy) = static_cast<uint32_t>(copies + (copy + edge - a) % copies);
				}
				continue;
			}
			for (std::size_t copy = copies - 1; copy > 0; copy--) {
				std::swap(bit(edge, copy), bit(edge, random() % (copy + 1)));
			}
		}

		auto good = [&](std::size_t copy) {
			for (std::size_t i = 0; i < row.edges; i++) {
				const std::vector<uint32_t>& known = neighbours[bit(i, copy)];
				for (std::size_t j = 0; j < i; j++) {
					if (bit(i, copy) == bit(j, copy) || std::find(known.begin(), known.end(), bit(j, copy)) != known.end()) {
						return false;
					}
				}
			}
			return true;
		};
		auto remember = [&](std::size_t copy) {
			for (std::size_t i = 0; i < row.edges; i++) {
				for (std::size_t j = 0; j < row.edges; j++) {
					if (i != j) neighbours[bit(i, copy)].push_back(bit(j, copy));
				}
			}
		};
		auto forget = [&](std::size_t copy) {
			for (std::size_t i = 0; i < row.edges; i++) {
				std::vector<uint32_t>& known = neighbours[bit(i, copy)];
				for (std::size_t j = 0; j < row.edges; j++) {
					if (i != j) known.erase(std::find(known.begin(), known.end(), bit(j, copy)));
				}
			}
		};

		const std::size_t movable = first ? a : row.edges; // the chain must stay
		for (std::size_t copy = 0; copy < copies; copy++) {
			for (int tries = 0; tries < 200 && !good(copy); tries++) {
				const std::size_t edge = random() % movable;
				const std::size_t other = random() % copies;
				if (other == copy) {
					continue;
				}
				if (other > copy) { // checked later
					std::swap(bit(edge, copy), bit(edge, other));
					continue;
				}

				// The other check was good: it must stay good
				forget(other);
				std::swap(bit(edge, copy), bit(edge, other));
				if (!good(other)) {
					std::swap(bit(edge, copy), bit(edge, other));
				}
				remember(other);
			}
			loops += !good(copy);
			remember(copy);
		}
		rows.push_back(std::move(row));
	};

	add_row(3, 2, true);
	for (const Protograph::CheckType& type : protograph.types) {
		for (std::size_t i = 0; i < type.count; i++) {
			add_row(type.a, type.b, false);
		}
	}
}

/**
 * The bits B are a chain in the first row. Check i is:
 *
 *     3 bits A XOR B[i] XOR B[i + 1] = 0
 *
 * So B is computed one bit after the other. The last check must come back to B[0]: this works only
 * when the number of ones in A is even. So the data is all the bits A except the last one, and B[0].
 */
Frame ProtographLDPC::encode(const Frame& to_encode) const {
	const std::size_t data_bytes = data_bits() / 8;
	const std::size_t blocks = (to_encode.getsize() + data_bytes - 1) / data_bytes;

	Frame encoded(blocks * block_bits() / 8);
	encoded.fill(0);

	for (std::size_t block = 0; block < blocks; block++) {
		std::vector<uint8_t> bits(block_bits(), 0);
		for (std::size_t i = 0; i < data_bits(); i++) {
			const std::size_t byte = block * data_bytes + i / 8;
			const bool value = byte < to_encode.getsize() && to_encode.getbit(byte, i % 8);
			bits[i + 1 < copies ? i : copies] = value; // the last one is B[0]
		}
		bits[copies - 1] = static_cast<uint8_t>(std::accumulate(bits.begin(), bits.begin() + static_cast<std::ptrdiff_t>(copies - 1), std::size_t{0}) % 2);

		for (std::size_t copy = 0; copy + 1 < copies; copy++) {
			uint8_t sum = bits[copies + copy];
			for (std::size_t edge = 0; edge < 3; edge++) {
				sum ^= bits[rows[0].bits[edge * copies + copy]];
			}
			bits[copies + copy + 1] = sum;
		}

		for (std::size_t row = 1; row < rows.size(); row++) {
			for (std::size_t i = 0; i < rows[row].bits.size(); i++) {
				bits[(row + 1) * copies + i % copies] ^= bits[rows[row].bits[i]];
			}
		}

		const std::size_t start = block * block_bits() / 8;
		for (std::size_t i = 0; i < bits.size(); i++) {
			encoded[start + i / 8] = static_cast<uint8_t>(encoded[start + i / 8] | bits[i] << (i % 8));
		}
	}
	return encoded;
}

// tanh(x / 2) and its inverse, much faster than the standard ones. Almost exact for the small values.
// Not good for the values that are almost sure, so only used by the checks that have a parity bit:
// it is never sure
static float half_tanh(float x) {
	x = std::clamp(x / 2, -4.97f, 4.97f);
	const float s = x * x;
	return x * (135135 + s * (17325 + s * (378 + s))) / (135135 + s * (62370 + s * (3150 + s * 28)));
}

static float inverse_half_tanh(float x) {
	const float s = x * x;
	return 2 * x / (1 - s / (3 - 4 * s / (5 - 9 * s / (7 - 16 * s / (9 - s * 25 / 11)))));
}

/**
 * @brief Each check of the row tells its core bits what they should be.
 * @param parity half_tanh() of the parity bits. Null for the first row.
 * @param messages Last thing each check said to each bit.
 */
void ProtographLDPC::update_row(const Row& row, const float* parity, std::vector<float>& messages, std::vector<float>& core) const {
	static constexpr std::size_t GROUP = 256; // checks computed together: faster
	float values[MAX_EDGES][GROUP];
	float before[GROUP];
	float after[MAX_EDGES][GROUP];

	// All the messages first, from the same core bits
	std::vector<float> changes(messages.size());
	for (std::size_t start = 0; start < copies; start += GROUP) {
		const std::size_t count = std::min(GROUP, copies - start);

		for (std::size_t edge = 0; edge < row.edges; edge++) {
			const uint32_t* bits = &row.bits[edge * copies + start];
			const float* old = &messages[edge * copies + start];
			for (std::size_t i = 0; i < count; i++) values[edge][i] = core[bits[i]] - old[i]; // a check must not listen to itself
			if (parity) {
				for (std::size_t i = 0; i < count; i++) values[edge][i] = half_tanh(values[edge][i]);
			} else {
				for (std::size_t i = 0; i < count; i++) values[edge][i] = std::tanh(values[edge][i] / 2);
			}
		}

		// Product of all the other bits: the ones before, and the ones after
		for (std::size_t i = 0; i < count; i++) {
			before[i] = parity ? parity[start + i] : 1;
			after[row.edges - 1][i] = 1;
		}
		for (std::size_t edge = row.edges - 1; edge > 0; edge--) {
			for (std::size_t i = 0; i < count; i++) after[edge - 1][i] = after[edge][i] * values[edge][i];
		}
		for (std::size_t edge = 0; edge < row.edges; edge++) {
			float* old = &messages[edge * copies + start];
			float* change = &changes[edge * copies + start];
			for (std::size_t i = 0; i < count; i++) {
				const float product = before[i] * after[edge][i];
				const float message = parity ? inverse_half_tanh(product) : 2 * std::atanh(std::clamp(product, -0.9999999f, 0.9999999f));
				change[i] = message - old[i];
				old[i] = message;
				before[i] *= values[edge][i];
			}
		}
	}

	for (std::size_t i = 0; i < changes.size(); i++) core[row.bits[i]] += changes[i];
}

bool ProtographLDPC::first_checks_good(const std::vector<float>& core) const {
	for (std::size_t copy = 0; copy < copies; copy++) {
		bool sum = false;
		for (std::size_t edge = 0; edge < rows[0].edges; edge++) {
			sum ^= core[rows[0].bits[edge * copies + copy]] < 0;
		}
		if (sum) {
			return false;
		}
	}
	return true;
}

/**
 * Only the core bits are repaired: each parity bit is in one check, so it always says the same thing.
 * The first row is enough to know when it is finished.
 */
std::vector<bool> ProtographLDPC::decode_block(const float* soft_bits) const {
	std::vector<float> core(soft_bits, soft_bits + 2 * copies);
	std::vector<float> parity(soft_bits + 2 * copies, soft_bits + block_bits());
	for (float& value : parity) value = half_tanh(value);

	std::vector<std::vector<float>> messages;
	for (const Row& row : rows) messages.emplace_back(row.bits.size(), 0.0f);

	for (std::size_t iteration = 0; iteration < MAX_ITERATIONS; iteration++) {
		for (std::size_t row = 1; row < rows.size(); row++) {
			update_row(rows[row], &parity[(row - 1) * copies], messages[row], core);
		}
		update_row(rows[0], nullptr, messages[0], core);
		if (first_checks_good(core)) {
			break;
		}
	}

	std::vector<bool> bits(core.size());
	for (std::size_t i = 0; i < bits.size(); i++) bits[i] = core[i] < 0;
	return bits;
}

Frame ProtographLDPC::decode(const std::vector<float>& soft_bits) const {
	if (soft_bits.size() % block_bits() != 0) {
		throw std::invalid_argument("ProtographLDPC: the number of soft bits must be a multiple of the block size");
	}

	const std::size_t blocks = soft_bits.size() / block_bits();
	Frame decoded(blocks * data_bits() / 8);
	decoded.fill(0);
	for (std::size_t block = 0; block < blocks; block++) {
		const std::vector<bool> bits = decode_block(&soft_bits[block * block_bits()]);
		for (std::size_t i = 0; i < data_bits(); i++) {
			const std::size_t place = block * data_bits() + i;
			if (bits[i + 1 < copies ? i : copies]) {
				decoded[place / 8] = static_cast<uint8_t>(decoded[place / 8] | 1 << (place % 8));
			}
		}
	}
	return decoded;
}
