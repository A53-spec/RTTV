#include "link/packet.hpp"

#include "signal/LFSR.hpp"

#include <algorithm>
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
                                    | static_cast<int>(header.settings.fec) << 3 | static_cast<int>(header.type) << 5);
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
    if (bits < 2 || bits > 12 || bits % 2 != 0 || interleaver > 2 || bytes[1] >> 5 > 2) return {};

    PacketHeader header;
    header.settings = {1u << bits, static_cast<InterleaverType>(interleaver), (bytes[1] & 4) != 0,
                       static_cast<FecType>(bytes[1] >> 3 & 3)};
    header.width = get16(bytes, 2);
    header.height = get16(bytes, 4);
    header.frame_index = get16(bytes, 6);
    header.data_crc = get16(bytes, 8);
    header.type = static_cast<DataType>(bytes[1] >> 5);
    return header;
}

std::optional<PacketHeader> decode_header(const IQ& symbols, const std::vector<float>& weights) {
    return read_header(get_fec(FecType::Conv34)->decode(QAM(4).soft_demodulate(symbols, weights)));
}

/**
 * @throws std::invalid_argument if the data does not have PACKET_DATA_SIZE bytes.
 */
IQ make_symbols(PacketHeader header, const Frame& data) {
    if (data.getsize() != PACKET_DATA_SIZE) {
        throw std::invalid_argument("Packet data has the wrong size");
    }
    header.data_crc = crc16(data.data(), data.getsize());

    IQ symbols = QAM(4).modulate({get_fec(FecType::Conv34)->encode(write_header(header))});
    symbols.append(FrameCoder(header.settings).encode({data}));
    return symbols;
}

IQ make_packet(const PacketHeader& header, const Frame& data) {
    IQ packet(sync_symbols());
    packet.append(make_symbols(header, data));
    return packet;
}

// Part of the bits that are different in two signals, from 0 to 1
static float compare_bits(const IQ& a, const IQ& b, QAM qam) {
    const Frame difference = qam.demodulate(a, a.getsize() * 2)[0] ^ qam.demodulate(b, b.getsize() * 2)[0];
    int count = 0;
    for (std::size_t i = 0; i < difference.getsize(); i++) count += std::popcount(difference[i]);
    return static_cast<float>(count) / static_cast<float>(difference.getsize() * 8);
}

ReceivedPacket decode_packet(const PacketHeader& header, const IQ& symbols, const std::vector<float>& weights) {
    FrameCoder coder(header.settings);
    ReceivedPacket packet;
    packet.header = header;
    packet.symbols = symbols;
    packet.data = coder.decode(symbols, 1, PACKET_DATA_SIZE, weights)[0];
    packet.intact = crc16(packet.data.data(), PACKET_DATA_SIZE) == header.data_crc;

    if (packet.intact && header.settings.fec != FecType::None) {
        // Send the right data again, to see which bits were wrong
        packet.repaired = compare_bits(symbols, coder.encode({packet.data}), QAM(header.settings.qam_order));
    }

    float error = 0;
    float total = 0;
    for (std::size_t i = 0; i < symbols.getsize(); i++) {
        const float weight = weights.empty() ? 1 : weights[i];
        error += weight * std::norm(symbols.get_iq(i) - coder.get_modulation().nearest(symbols.get_iq(i)));
        total += weight;
    }
    packet.quality = -10.0f * std::log10(std::max(error / std::max(total, 1e-9f), 1e-9f));
    return packet;
}
