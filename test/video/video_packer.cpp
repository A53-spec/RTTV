#include "video/video_packer.hpp"
#include <algorithm>
#include <cstdio>
#include <random>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

using Picture = std::vector<uint8_t>;

int main() {
    std::mt19937 rng(1);
    std::vector<Picture> pictures;
    for (int i = 0; i < 300; i++) {
        Picture picture(i % 7 == 0 ? rng() % 3 : rng() % 1500); // some are very small, or empty
        for (uint8_t& value : picture) value = static_cast<uint8_t>(rng());
        pictures.push_back(picture);
    }

    for (std::size_t size : {3, 10, 192, 256}) {
        VideoPacker packer;
        std::vector<Frame> packets;
        for (const Picture& picture : pictures) {
            packer.add(picture);
            if (rng() % 2) while (packer.waiting() > 0) packets.push_back(packer.next(size)); // not always full
        }
        while (packer.waiting() > 0) packets.push_back(packer.next(size));
        packets.push_back(packer.next(size)); // empty

        // Nothing lost
        VideoUnpacker unpacker;
        std::vector<Picture> received;
        for (const Frame& packet : packets) {
            CHECK(packet.getsize() == size);
            for (Picture& picture : unpacker.add(packet)) received.push_back(std::move(picture));
        }
        CHECK(received == pictures);

        // Lost packets: some pictures are missing, but the others are right and in the same order
        VideoUnpacker lossy;
        std::size_t next = 0;
        std::size_t count = 0;
        for (const Frame& packet : packets) {
            if (rng() % 50 == 0) {
                lossy.lost();
                continue;
            }
            for (const Picture& picture : lossy.add(packet)) {
                const auto found = std::find(pictures.begin() + static_cast<std::ptrdiff_t>(next), pictures.end(), picture);
                CHECK(found != pictures.end());
                if (found != pictures.end()) next = static_cast<std::size_t>(found - pictures.begin()) + 1;
                count++;
            }
        }
        CHECK(count < pictures.size() && (size < 192 || count > pictures.size() / 2));
    }

    // Starts in the middle of a picture: waits for the next one
    VideoPacker packer;
    packer.add(Picture(300, 1));
    packer.add(Picture(5, 2));
    packer.next(192);
    CHECK(VideoUnpacker().add(packer.next(192)) == std::vector<Picture>{Picture(5, 2)});

    // Random packets must never crash
    VideoUnpacker unpacker;
    for (int i = 0; i < 10000; i++) {
        Frame packet(rng() % 200);
        packet.fill_random();
        unpacker.add(packet);
    }

    for (std::size_t size : {0, 2, 257}) {
        bool threw = false;
        try { packer.next(size); } catch (const std::invalid_argument&) { threw = true; }
        CHECK(threw);
    }
    bool threw = false;
    try { packer.add(Picture(70000)); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
