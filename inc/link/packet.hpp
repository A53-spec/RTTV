#pragma once

#include "link/frame_coder.hpp"

#include <cstdint>
#include <optional>

/*
 * A packet carries one frame of an image:
 *
 *     sync (128 symbols) | header (48 symbols) | data (1 frame)
 *
 * The sync is always the same. The header is always in QPSK, and tells how the data is sent.
 */

static constexpr std::size_t PACKET_DATA_SIZE = 192; // bytes, a multiple of 3 for 4096-QAM
static constexpr std::size_t HEADER_SIZE = 12;       // bytes
static constexpr std::size_t HEADER_SYMBOLS = HEADER_SIZE * 4;

struct PacketHeader {
    CoderSettings settings;
    uint16_t width = 0;       // size of the image
    uint16_t height = 0;
    uint16_t frame_index = 0; // place of the data in the image
    uint16_t data_crc = 0;
};

const std::vector<std::complex<float>>& sync_symbols();

// Checksum: changes when some bytes are wrong (CRC-16/CCITT-FALSE)
uint16_t crc16(const uint8_t* data, std::size_t size);

Frame write_header(const PacketHeader& header);
std::optional<PacketHeader> read_header(const Frame& bytes); // nothing if it is damaged

// Symbols of a packet. The data must have PACKET_DATA_SIZE bytes, data_crc is filled here
IQ make_packet(PacketHeader header, const Frame& data);
