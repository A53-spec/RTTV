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

/**
 * Longer than the CRC-16: a damaged packet is decoded several times, and must never be
 * intact by chance.
 */
uint32_t crc24(const uint8_t* data, std::size_t size) {
    uint32_t crc = 0xB704CE;
    for (std::size_t i = 0; i < size; i++) {
        crc ^= static_cast<uint32_t>(data[i]) << 16;
        for (int bit = 0; bit < 8; bit++) crc = crc << 1 ^ (crc & 0x800000 ? 0x864CFB : 0);
    }
    return crc & 0xFFFFFF;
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

    const CoderSettings& settings = header.settings;
    bytes[0] = static_cast<uint8_t>(std::countr_zero(settings.qam_order) | static_cast<int>(settings.fec) << 4); // bits per symbol
    bytes[1] = static_cast<uint8_t>(static_cast<int>(settings.interleaver) | (settings.scrambler ? 4 : 0)
                                    | static_cast<int>(settings.ldpc) << 3 | static_cast<int>(header.type) << 5);
    put16(bytes, 2, header.width);
    put16(bytes, 4, header.height);
    put16(bytes, 6, header.frame_index);
    put16(bytes, 8, header.frame_count);
    bytes[10] = header.packets;
    bytes[11] = 0; // not used yet
    put16(bytes, 12, crc16(bytes.data(), 12));

    return bytes;
}

std::optional<PacketHeader> read_header(const Frame& bytes) {
    if (bytes.getsize() != HEADER_SIZE || get16(bytes, 12) != crc16(bytes.data(), 12)) return {};

    const int bits = bytes[0] & 15;
    const int fec = bytes[0] >> 4;
    const int interleaver = bytes[1] & 3;
    const int ldpc = bytes[1] >> 3 & 3;
    const int type = bytes[1] >> 5;
    if (bits < 2 || bits > 12 || bits % 2 != 0 || fec >= FEC_COUNT || interleaver > 2 || ldpc > 2 || type > 2 || bytes[10] == 0) return {};

    PacketHeader header;
    header.settings = {1u << bits, static_cast<InterleaverType>(interleaver), (bytes[1] & 4) != 0, static_cast<FecType>(fec), static_cast<LdpcType>(ldpc)};
    header.width = get16(bytes, 2);
    header.height = get16(bytes, 4);
    header.frame_index = get16(bytes, 6);
    header.frame_count = get16(bytes, 8);
    header.type = static_cast<DataType>(type);
    header.packets = bytes[10];
    return header;
}

PacketHeader next_header(PacketHeader header, std::size_t distance) {
    std::size_t index = header.frame_index + distance;
    if (header.frame_count > 0) index %= header.frame_count;
    header.frame_index = static_cast<uint16_t>(index);
    return header;
}

std::optional<PacketHeader> decode_header(const IQ& symbols, const std::vector<float>& weights) {
    return read_header(get_fec(FecType::Conv34)->decode(QAM(4).soft_demodulate(symbols, weights)));
}

IQ make_header_symbols(const PacketHeader& header) {
    return QAM(4).modulate({get_fec(FecType::Conv34)->encode(write_header(header))});
}

std::vector<std::size_t> make_groups(const CoderSettings& settings, std::size_t packets) {
    const bool is_long = settings.ldpc == LdpcType::Long && settings.fec != FecType::None && settings.fec != FecType::Conv34;
    std::vector<std::size_t> groups;
    for (std::size_t size : {4, 2, 1}) {
        while (packets >= size && (is_long || size == 1)) {
            groups.push_back(size);
            packets -= size;
        }
    }
    return groups;
}

std::size_t count_symbols(const CoderSettings& settings, std::size_t packets) {
    const FrameCoder coder(settings);
    std::size_t sizes[5] = {}; // for each size of group, 0 = not known yet
    std::size_t count = 0;
    for (std::size_t group : make_groups(settings, packets)) {
        if (sizes[group] == 0) sizes[group] = coder.count_symbols(group * LDPC_DATA_SIZE);
        count += sizes[group];
    }
    return count;
}

/**
 * @throws std::invalid_argument if a frame does not have PACKET_DATA_SIZE bytes.
 */
IQ make_symbols(const CoderSettings& settings, const Frames& group) {
    Frame bytes(group.size() * LDPC_DATA_SIZE);
    for (std::size_t i = 0; i < group.size(); i++) {
        if (group[i].getsize() != PACKET_DATA_SIZE) throw std::invalid_argument("Packet data has the wrong size");
        uint8_t* packet = bytes.data() + i * LDPC_DATA_SIZE;
        const uint32_t checksum = crc24(group[i].data(), PACKET_DATA_SIZE);
        std::copy_n(group[i].data(), PACKET_DATA_SIZE, packet);
        for (std::size_t k = 0; k < CHECKSUM_SIZE; k++) packet[PACKET_DATA_SIZE + k] = static_cast<uint8_t>(checksum >> (16 - 8 * k));
    }
    return FrameCoder(settings).encode({bytes});
}

IQ make_packet(const PacketHeader& header, const Frame& data) {
    IQ packet(sync_symbols());
    packet.append(make_header_symbols(header));
    packet.append(make_symbols(header.settings, {data}));
    return packet;
}

// Part of the bits that are different in two signals, from 0 to 1
static float compare_bits(const IQ& a, const IQ& b, QAM qam) {
    const Frame difference = qam.demodulate(a, a.getsize() * 2)[0] ^ qam.demodulate(b, b.getsize() * 2)[0];
    int count = 0;
    for (std::size_t i = 0; i < difference.getsize(); i++) count += std::popcount(difference[i]);
    return static_cast<float>(count) / static_cast<float>(difference.getsize() * 8);
}

std::vector<ReceivedPacket> decode_group(const PacketHeader& header, std::size_t packets, const IQ& symbols, const std::vector<float>& weights) {
    FrameCoder coder(header.settings);
    const Frame bytes = coder.decode(symbols, 1, packets * LDPC_DATA_SIZE, weights)[0];

    float error = 0;
    float total = 0;
    for (std::size_t i = 0; i < symbols.getsize(); i++) {
        const float weight = weights.empty() ? 1 : weights[i];
        error += weight * std::norm(symbols.get_iq(i) - coder.get_modulation().nearest(symbols.get_iq(i)));
        total += weight;
    }
    const float quality = -10.0f * std::log10(std::max(error / std::max(total, 1e-9f), 1e-9f));

    std::vector<ReceivedPacket> result;
    bool all_intact = true;
    for (std::size_t i = 0; i < packets; i++) {
        const uint8_t* start = bytes.data() + i * LDPC_DATA_SIZE;
        const uint8_t* checksum = start + PACKET_DATA_SIZE;
        const std::size_t first = i * symbols.getsize() / packets;

        ReceivedPacket packet;
        packet.header = next_header(header, i);
        packet.data = Frame(start, PACKET_DATA_SIZE);
        packet.intact = crc24(start, PACKET_DATA_SIZE) == (static_cast<uint32_t>(checksum[0]) << 16 | static_cast<uint32_t>(checksum[1]) << 8 | checksum[2]);
        packet.symbols = symbols.slice(first, (i + 1) * symbols.getsize() / packets - first);
        packet.quality = quality;
        all_intact &= packet.intact;
        result.push_back(std::move(packet));
    }

    if (all_intact && header.settings.fec != FecType::None) {
        // Send the right data again, to see which bits were wrong
        const float repaired = compare_bits(symbols, coder.encode({bytes}), QAM(header.settings.qam_order));
        for (ReceivedPacket& packet : result) packet.repaired = repaired;
    }
    return result;
}
