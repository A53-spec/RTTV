#include "fec/conv_fec.hpp"

#include "fec/conv_code.hpp"

Frame ConvFec::encode(const Frame& to_encode) const {
	std::vector<uint8_t> bits;
	for (std::size_t i = 0; i < to_encode.getsize() * 8; i++) bits.push_back(to_encode.getbit(i / 8, i % 8));

	bits.resize(bits.size() + ConvCode::TAIL);
	while (bits.size() % 3 != 0) bits.push_back(0);
	const std::vector<uint8_t> coded = ConvCode::encode(bits);

	// The last byte can be half used. Its zeros are also what the code gives for more zeros
	Frame result((coded.size() + 7) / 8);
	for (std::size_t i = 0; i < coded.size(); i++) result.setbit(i / 8, i % 8, coded[i]);
	return result;
}

Frame ConvFec::decode(const std::vector<float>& soft_bits) const {
	const std::vector<uint8_t> bits = ConvCode::decode(soft_bits);
	if (bits.size() < ConvCode::TAIL) return Frame();

	// Fewer than 8 zeros were added after the tail, so they never make one more byte
	Frame result((bits.size() - ConvCode::TAIL) / 8);
	for (std::size_t i = 0; i < result.getsize() * 8; i++) result.setbit(i / 8, i % 8, bits[i]);
	return result;
}
