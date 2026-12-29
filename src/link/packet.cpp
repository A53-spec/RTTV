#include "link/packet.hpp"

#include "signal/LFSR.hpp"

#include <bit>
#include <cmath>
#include <stdexcept>

const std::vector<std::complex<float>>& sync_symbols() {
    static const std::vector<std::complex<float>> symbols = [] {
        LFSR lfsr(9, {4, 8}, {1, 1, 1, 1, 1, 1, 1, 1, 1});
        const float level = std::sqrt(0.5f);

        std::vector<std::complex<float>> result;
        for (int i = 0; i < 128; i++) {
            float I = lfsr.step() ? level : -level;
            float Q = lfsr.step() ? level : -level;
            result.push_back({I, Q});
        }
        return result;
    }();

    return symbols;
}

uint16_t crc16(const uint8_t* data, std::size_t size) {
    unsigned int crc = 0xFFFF;

    for (std::size_t i = 0; i < size; i++) {
        crc ^= static_cast<unsigned int>(data[i]) << 8;
        for (int bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000) ? (crc << 1) ^ 0x1021 : crc << 1;
        }
    }

    return static_cast<uint16_t>(crc);
}

static void put16(Frame& bytes, std::size_t position, uint16_t value) {
    bytes[position] = static_cast<uint8_t>(value >> 8);
    bytes[position + 1] = static_cast<uint8_t>(value);
}

static uint16_t get16(const Frame& bytes, std::size_t position) {
    return static_cast<uint16_t>(bytes[position] << 8 | bytes[position + 1]);
}

Frame write_header(const PacketHeader& header) {
    Frame bytes(HEADER_SIZE);

    bytes[0] = static_cast<uint8_t>(std::countr_zero(header.settings.qam_order)); // bits per symbol
    bytes[1] = static_cast<uint8_t>(static_cast<int>(header.settings.interleaver) | (header.settings.scrambler ? 4 : 0)
                                    | static_cast<int>(header.settings.fec) << 3 | (header.compressed ? 32 : 0));
    put16(bytes, 2, header.width);
    put16(bytes, 4, header.height);
    put16(bytes, 6, header.frame_index);
    put16(bytes, 8, header.data_crc);
    put16(bytes, 10, crc16(bytes.data(), 10));

    return bytes;
}

std::optional<PacketHeader> read_header(const Frame& bytes) {
    if (bytes.getsize() != HEADER_SIZE || get16(bytes, 10) != crc16(bytes.data(), 10)) return {};

    const unsigned int bits = bytes[0];
    const unsigned int interleaver = bytes[1] & 3;
    if (bits < 2 || bits > 12 || bits % 2 != 0 || interleaver > 2 || bytes[1] > 63) return {};

    PacketHeader header;
    header.settings = {1u << bits, static_cast<InterleaverType>(interleaver), (bytes[1] & 4) != 0,
                       static_cast<FecType>(bytes[1] >> 3 & 3)};
    header.width = get16(bytes, 2);
    header.height = get16(bytes, 4);
    header.frame_index = get16(bytes, 6);
    header.data_crc = get16(bytes, 8);
    header.compressed = (bytes[1] & 32) != 0;
    return header;
}

std::optional<PacketHeader> decode_header(const IQ& symbols) {
    return read_header(get_fec(FecType::Conv34)->decode(QAM(4).soft_demodulate(symbols)));
}

/**
 * @throws std::invalid_argument if the data does not have PACKET_DATA_SIZE bytes.
 */
IQ make_packet(PacketHeader header, const Frame& data) {
    if (data.getsize() != PACKET_DATA_SIZE) {
        throw std::invalid_argument("Packet data has the wrong size");
    }
    header.data_crc = crc16(data.data(), data.getsize());

    IQ packet(sync_symbols());
    packet.append(QAM(4).modulate({get_fec(FecType::Conv34)->encode(write_header(header))}));
    packet.append(FrameCoder(header.settings).encode({data}));
    return packet;
}
