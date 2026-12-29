#include "video/video_packer.hpp"

#include <algorithm>
#include <stdexcept>

static const std::size_t HEADER = 2; // bytes
static const uint8_t NO_START = 255;

/**
 * @throws std::invalid_argument if the picture has more than 65535 bytes.
 */
void VideoPacker::add(const std::vector<uint8_t>& picture) {
    if (picture.size() > 0xFFFF) throw std::invalid_argument("Compressed picture is too big");

    starts.push_back(bytes.size());
    bytes.push_back(static_cast<uint8_t>(picture.size() >> 8));
    bytes.push_back(static_cast<uint8_t>(picture.size()));
    bytes.insert(bytes.end(), picture.begin(), picture.end());
}

/**
 * @throws std::invalid_argument if frame_size is not from 3 to 256.
 */
Frame VideoPacker::next(std::size_t frame_size) {
    if (frame_size <= HEADER || frame_size > 256) throw std::invalid_argument("Video packets need 3 to 256 bytes");

    const std::size_t used = std::min(frame_size - HEADER, bytes.size());
    Frame packet(frame_size);
    packet[0] = !starts.empty() && starts[0] < used ? static_cast<uint8_t>(starts[0]) : NO_START;
    packet[1] = static_cast<uint8_t>(used);
    std::copy(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(used), packet.data() + HEADER);

    bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(used));
    std::erase_if(starts, [&](std::size_t start) { return start < used; });
    for (std::size_t& start : starts) start -= used;
    return packet;
}

void VideoUnpacker::lost() {
    bytes.clear();
    skipping = true;
}

std::vector<std::vector<uint8_t>> VideoUnpacker::add(const Frame& packet) {
    if (packet.getsize() < HEADER || packet[1] > packet.getsize() - HEADER) {
        lost();
        return {};
    }

    const uint8_t* data = packet.data() + HEADER;
    const std::size_t used = packet[1];
    const std::size_t start = std::min<std::size_t>(packet[0], used);
    std::vector<std::vector<uint8_t>> pictures;

    // End of the current picture
    if (!skipping) {
        bytes.insert(bytes.end(), data, data + start);
        take_pictures(pictures);
    }

    // New pictures. If the current one is not complete, TX has started another video
    if (start < used) {
        bytes.assign(data + start, data + used);
        skipping = false;
        take_pictures(pictures);
    }
    return pictures;
}

void VideoUnpacker::take_pictures(std::vector<std::vector<uint8_t>>& pictures) {
    while (bytes.size() >= 2) {
        const std::size_t size = static_cast<std::size_t>(bytes[0] << 8 | bytes[1]);
        if (bytes.size() < 2 + size) return;

        const auto end = bytes.begin() + static_cast<std::ptrdiff_t>(2 + size);
        pictures.emplace_back(bytes.begin() + 2, end);
        bytes.erase(bytes.begin(), end);
    }
}
