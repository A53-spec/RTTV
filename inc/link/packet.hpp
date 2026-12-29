#pragma once

#include "link/frame_coder.hpp"

#include <cstdint>
#include <optional>

/*
 * A packet carries one frame of an image:
 *
 *     sync (128 symbols) | header (68 symbols) | data (1 frame)
 *
 * The sync is always the same. The header tells how the data is sent. It is always in
 * QPSK with the convolutional code.
 */

static constexpr std::size_t PACKET_DATA_SIZE = 192; // bytes, a multiple of 3 for 4096-QAM
static constexpr std::size_t HEADER_SIZE = 12;       // bytes
static constexpr std::size_t HEADER_CODED_SIZE = 17;  // bytes, with the error correction
static constexpr std::size_t HEADER_SYMBOLS = HEADER_CODED_SIZE * 4;

// What is in the data: pixels, squares of compress_image(), or a part of a VideoPacker stream
enum class DataType { Pixels, Compressed, Video };

struct PacketHeader {
    CoderSettings settings;
    uint16_t width = 0;       // size of the image
    uint16_t height = 0;
    uint16_t frame_index = 0; // place of the data in the image, or number of the packet for a video
    uint16_t data_crc = 0;
    DataType type = DataType::Pixels;
};

const std::vector<std::complex<float>>& sync_symbols();

// Checksum: changes when some bytes are wrong (CRC-16/CCITT-FALSE)
uint16_t crc16(const uint8_t* data, std::size_t size);

Frame write_header(const PacketHeader& header);
std::optional<PacketHeader> read_header(const Frame& bytes); // nothing if it is damaged

// The same from the header symbols of a packet. weights: see Modulation::soft_demodulate()
std::optional<PacketHeader> decode_header(const IQ& symbols, const std::vector<float>& weights = {});

// Header and data symbols of a packet. The data must have PACKET_DATA_SIZE bytes, data_crc is filled here
IQ make_symbols(PacketHeader header, const Frame& data);

// The same after the sync symbols
IQ make_packet(const PacketHeader& header, const Frame& data);

struct ReceivedPacket {
    PacketHeader header;
    Frame data;
    bool intact = false; // the checksum of the data is right
    float repaired = 0;  // part of the bits repaired by the error correction, from 0 to 1. Only known when intact
    IQ symbols;          // data symbols, after the corrections
    float quality = 0;   // signal power / error power of the symbols, in dB
};

// Decode the data symbols of a packet
ReceivedPacket decode_packet(const PacketHeader& header, const IQ& symbols, const std::vector<float>& weights = {});
