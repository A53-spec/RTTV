#include "image/image.hpp"
#include <fstream>
#include <cstdio>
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

int main() {
    // Cut into frames and put back together, also when the last frame is not full
    const Image image = test_image();
    CHECK(image.width == 256 && image.height == 192);
    CHECK(image.pixels.size() == 256 * 192 * 3);
    for (std::size_t frame_size : {192, 1000}) {
        const Frames frames = image_to_frames(image, frame_size);
        CHECK(frames.size() == (image.pixels.size() + frame_size - 1) / frame_size);
        CHECK(frames.back().getsize() == frame_size);
        Image copy(image.width, image.height);
        for (std::size_t i = 0; i < frames.size(); i++) write_frame(copy, i, frames[i]);
        CHECK(copy.pixels == image.pixels);
        write_frame(copy, frames.size(), frames[0]); // after the end: ignored
        CHECK(copy.pixels == image.pixels);
    }
    CHECK(image_to_frames(Image(), 192).empty());
    CHECK_INVALID(image_to_frames(image, 0));

    // Read a 4 x 2 file, half red and half blue
    const std::string name = "image_test.ppm";
    std::string pixels;
    for (int row = 0; row < 2; row++) pixels += std::string("\xFF\0\0\xFF\0\0\0\0\xFF\0\0\xFF", 12);
    std::ofstream(name, std::ios::binary) << "P6\n4 2\n255\n" << pixels;
    const auto full = load_image(name, 256);
    CHECK(full && full->width == 4 && full->height == 2);
    CHECK(full && std::string(full->pixels.begin(), full->pixels.end()) == pixels);

    // Made smaller, with the same proportions
    const auto small = load_image(name, 2);
    CHECK(small && small->width == 2 && small->height == 1);
    CHECK(small && small->pixels == std::vector<uint8_t>({255, 0, 0, 0, 0, 255})); // red, blue
    const auto one = load_image(name, 1);
    CHECK(one && one->pixels == std::vector<uint8_t>({128, 0, 128})); // average of both
    std::remove(name.c_str());

    // Save as PNG and read again: nothing is lost
    const std::string png = "image_test.png";
    CHECK(save_png(image, png).has_value());
    const auto saved = load_image(png, 256);
    CHECK(saved && saved->width == image.width && saved->height == image.height && saved->pixels == image.pixels);
    std::remove(png.c_str());
    CHECK(!save_png(image, "does_not_exist/image.png"));
    CHECK(!save_png(Image(), png));

    // Not an image
    CHECK(!load_image("does_not_exist.png", 256));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
