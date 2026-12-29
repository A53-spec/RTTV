#pragma once

#include "signal/frame.hpp"

#include <cstdint>
#include <vector>

/*
 * Compressed pictures do not have the size of a packet. They are put one after the other,
 * with their size before each one, and cut to fill the packets:
 *
 *     first (1 byte) | used (1 byte) | [size (2 bytes)] [picture] [size] [picture]...
 *
 * first: where the first new picture starts in this packet, 255 if there is none. After a
 *        lost packet, RX continues from there.
 * used:  number of bytes used. The end of the packet can be empty.
 */

/**
 * @class VideoPacker
 * @brief TX side: compressed pictures -> packets.
 */
class VideoPacker {
    public:
        void add(const std::vector<uint8_t>& picture);
        Frame next(std::size_t frame_size); // up to 256 bytes. Empty if there is nothing to send

        std::size_t waiting() const { return bytes.size(); } // bytes not sent yet
    private:
        std::vector<uint8_t> bytes;
        std::vector<std::size_t> starts; // of each picture in bytes
};

/**
 * @class VideoUnpacker
 * @brief RX side: packets -> compressed pictures. Only gives the complete ones.
 */
class VideoUnpacker {
    public:
        std::vector<std::vector<uint8_t>> add(const Frame& packet);
        void lost(); // a packet is missing here
    private:
        void take_pictures(std::vector<std::vector<uint8_t>>& pictures);

        std::vector<uint8_t> bytes; // picture being received
        bool skipping = true;       // until the start of the next picture
};
