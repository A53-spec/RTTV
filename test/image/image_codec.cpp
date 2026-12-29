#include "image/image_codec.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define CHECK_INVALID(expr) \
    do { \
        bool threw = false; \
        try { (void)(expr); } catch (const std::invalid_argument&) { threw = true; } \
        if (!threw) { std::printf("FAIL line %d: %s did not throw\n", __LINE__, #expr); failures++; } \
    } while (0)

// Average difference between the pixels of two images
static double difference(const Image& a, const Image& b) {
    double sum = 0;
    for (std::size_t i = 0; i < a.pixels.size(); i++) sum += std::abs(a.pixels[i] - b.pixels[i]);
    return sum / static_cast<double>(a.pixels.size());
}

static Image decompress(const Frames& frames, std::size_t width, std::size_t height) {
    Image image(width, height);
    for (const Frame& frame : frames) CHECK(decompress_frame(image, frame));
    return image;
}

int main() {
    std::mt19937 rng(1);

    // Better quality is bigger and closer to the image
    const Image image = test_image();
    std::size_t last_size = 0;
    double last_difference = 100;
    for (int quality : {10, 50, 90}) {
        const Frames frames = compress_image(image, quality, 192);
        const double now = difference(image, decompress(frames, 256, 192));
        std::printf("Quality %d: %zu frames, difference %.2f\n", quality, frames.size(), now);
        CHECK(frames.size() > last_size && now < last_difference);
        CHECK(std::all_of(frames.begin(), frames.end(), [](const Frame& frame) { return frame.getsize() == 192; }));
        last_size = frames.size();
        last_difference = now;
    }
    CHECK(last_difference < 2);
    CHECK(compress_image(image, 50, 192).size() < 256 * 192 * 3 / 192 / 40);

    // Plain colors come back, and the image can have any size
    for (auto [width, height] : {std::pair{1, 1}, {16, 16}, {17, 33}, {100, 3}}) {
        Image plain(static_cast<std::size_t>(width), static_cast<std::size_t>(height));
        for (std::size_t i = 0; i < plain.pixels.size(); i++) plain.pixels[i] = std::vector<uint8_t>{200, 100, 50}[i % 3];
        CHECK(difference(plain, decompress(compress_image(plain, 90, 192), plain.width, plain.height)) < 3);
    }

    // The frames can come in any order. A lost one only leaves a hole
    Frames frames = compress_image(image, 50, 192);
    const Image right = decompress(frames, 256, 192);
    std::shuffle(frames.begin(), frames.end(), rng);
    CHECK(decompress(frames, 256, 192).pixels == right.pixels);
    frames.pop_back();
    const Image hole = decompress(frames, 256, 192);
    std::size_t wrong = 0;
    for (std::size_t i = 0; i < hole.pixels.size(); i++) wrong += hole.pixels[i] != right.pixels[i] && hole.pixels[i] != 0;
    CHECK(hole.pixels != right.pixels && wrong == 0);

    // Noise is the worst image. It must still work with small frames and the best quality
    Image noise(64, 48);
    for (uint8_t& value : noise.pixels) value = static_cast<uint8_t>(rng());
    for (std::size_t size : {32, 192}) CHECK(compress_image(noise, 100, size).size() == 12);
    decompress(compress_image(noise, 100, 32), 64, 48);

    // Damaged frames must never crash
    const Frames good = compress_image(image, 50, 192);
    for (int i = 0; i < 20000; i++) {
        Frame bad = good[rng() % good.size()];
        if (i % 2) for (std::size_t byte = 4; byte < 192; byte++) bad[byte] = static_cast<uint8_t>(rng());
        else for (int bit = 0; bit < 5; bit++) bad[rng() % 192] ^= static_cast<uint8_t>(1 << rng() % 8);
        Image result(256, 192);
        decompress_frame(result, bad);
    }
    Image small(16, 16);
    CHECK(!decompress_frame(small, good.back())); // squares outside the image
    CHECK(!decompress_frame(small, Frame()));
    CHECK(!decompress_frame(small, Frame(192)));  // quality 0
    CHECK(small.pixels == Image(16, 16).pixels);

    CHECK(compress_image(Image(), 50, 192).empty());
    CHECK_INVALID(compress_image(image, 0, 192));
    CHECK_INVALID(compress_image(image, 101, 192));
    CHECK_INVALID(compress_image(image, 50, 31));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
