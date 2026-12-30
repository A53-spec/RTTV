#pragma once

#include "link/frame_coder.hpp"

#include <cstdint>
#include <optional>

/*
 * A packet carries one frame of an image, with a checksum:
 *
 *     one after the other: sync (128 symbols) | header (80 symbols) | packet
 *     OFDM, in each block: header, 6 times | packets
 *
 * The sync is always the same. The header tells how the packets are sent. It is always in
 * QPSK with the convolutional code.
 */

static constexpr std::size_t CHECKSUM_SIZE = 3;      // bytes
static constexpr std::size_t PACKET_DATA_SIZE = LDPC_DATA_SIZE - CHECKSUM_SIZE; // bytes, a multiple of 3: whole pixels
static constexpr std::size_t HEADER_SIZE = 14;       // bytes
static constexpr std::size_t HEADER_CODED_SIZE = 20; // bytes, with the error correction
static constexpr std::size_t HEADER_SYMBOLS = HEADER_CODED_SIZE * 4;
static constexpr std::size_t MAX_PACKETS = 255;      // after one header

// What is in the data: pixels, squares of compress_image(), or a part of a VideoPacker stream
enum class DataType { Pixels, Compressed, Video };

struct PacketHeader {
    CoderSettings settings;
    uint16_t width = 0;       // size of the image
    uint16_t height = 0;
    uint16_t frame_index = 0; // place of the data in the image, or number of the packet for a video
    uint16_t frame_count = 0; // the frame after the last one is 0 again. 0 for a video: never
    DataType type = DataType::Pixels;
    uint8_t packets = 1;      // after this header. frame_index is for the first one

    bool operator==(const PacketHeader&) const = default;
};

// Header of a packet that comes later in the same block
PacketHeader next_header(PacketHeader header, std::size_t distance);

const std::vector<std::complex<float>>& sync_symbols();

// Checksums: they change when some bytes are wrong
uint16_t crc16(const uint8_t* data, std::size_t size); // CRC-16/CCITT-FALSE
uint32_t crc24(const uint8_t* data, std::size_t size); // CRC-24/OPENPGP

Frame write_header(const PacketHeader& header);
std::optional<PacketHeader> read_header(const Frame& bytes); // nothing if it is damaged

// The same with the symbols of the header. weights: see Modulation::soft_demodulate()
IQ make_header_symbols(const PacketHeader& header);
std::optional<PacketHeader> decode_header(const IQ& symbols, const std::vector<float>& weights = {});

// The packets are coded in groups: 4 at a time while it is possible with LdpcType::Long, or 1
std::vector<std::size_t> make_groups(const CoderSettings& settings, std::size_t packets);
std::size_t count_symbols(const CoderSettings& settings, std::size_t packets); // without the header

// Symbols of a group of packets. Each frame must have PACKET_DATA_SIZE bytes
IQ make_symbols(const CoderSettings& settings, const Frames& group);

// Sync, header and symbols of one packet
IQ make_packet(const PacketHeader& header, const Frame& data);

struct ReceivedPacket {
    PacketHeader header;
    Frame data;
    bool intact = false;     // the checksum is right
    bool second_try = false; // damaged at first, then intact with a better measure of the channel. Only with OFDM
    float repaired = 0;      // part of the bits repaired by the error correction, from 0 to 1. Only known when the group is intact
    IQ symbols;              // data symbols, after the corrections
    float quality = 0;       // signal power / error power of the symbols, in dB
};

// Decode the symbols of a group. header: the one of its first packet
std::vector<ReceivedPacket> decode_group(const PacketHeader& header, std::size_t packets, const IQ& symbols, const std::vector<float>& weights = {});
