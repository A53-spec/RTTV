#include "image/image.hpp"

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <algorithm>
#include <stdexcept>

Image::Image(std::size_t image_width, std::size_t image_height)
    : width(image_width), height(image_height), pixels(image_width * image_height * 3) {}

std::expected<Image, std::string> load_image(const std::string& filename, std::size_t max_side) {
    int width = 0;
    int height = 0;
    uint8_t* data = stbi_load(filename.c_str(), &width, &height, nullptr, 3);

    if (data == nullptr) {
        return std::unexpected("Cannot read image '" + filename + "': " + stbi_failure_reason());
    }

    // Keep the proportions, never make it bigger
    const std::size_t w = static_cast<std::size_t>(width);
    const std::size_t h = static_cast<std::size_t>(height);
    const std::size_t longest = std::max({w, h, max_side});
    Image image(std::max<std::size_t>(w * max_side / longest, 1), std::max<std::size_t>(h * max_side / longest, 1));

    // Each new pixel is the average of the old pixels it covers
    for (std::size_t y = 0; y < image.height; y++) {
        for (std::size_t x = 0; x < image.width; x++) {
            const std::size_t x_start = x * w / image.width, x_end = (x + 1) * w / image.width;
            const std::size_t y_start = y * h / image.height, y_end = (y + 1) * h / image.height;

            for (std::size_t color = 0; color < 3; color++) {
                std::size_t sum = 0;
                for (std::size_t old_y = y_start; old_y < y_end; old_y++) {
                    for (std::size_t old_x = x_start; old_x < x_end; old_x++) {
                        sum += data[(old_y * w + old_x) * 3 + color];
                    }
                }

                const std::size_t count = (x_end - x_start) * (y_end - y_start);
                image.pixels[(y * image.width + x) * 3 + color] = static_cast<uint8_t>((sum + count / 2) / count);
            }
        }
    }

    stbi_image_free(data);
    return image;
}

std::expected<void, std::string> save_png(const Image& image, const std::string& filename) {
    const int width = static_cast<int>(image.width);
    const int height = static_cast<int>(image.height);

    if (image.pixels.empty() || stbi_write_png(filename.c_str(), width, height, 3, image.pixels.data(), width * 3) == 0) {
        return std::unexpected("Cannot write image '" + filename + "'");
    }
    return {};
}

/**
 * @brief Colour bars on top, a gradient at the bottom and a white disc in the middle.
 */
Image test_image() {
    static const uint8_t bars[8][3] = {{255, 255, 255}, {255, 255, 0}, {0, 255, 255}, {0, 255, 0},
                                       {255, 0, 255},   {255, 0, 0},   {0, 0, 255},   {0, 0, 0}};
    Image image(256, 192);

    for (std::size_t y = 0; y < image.height; y++) {
        for (std::size_t x = 0; x < image.width; x++) {
            uint8_t* pixel = &image.pixels[(y * image.width + x) * 3];
            int dx = static_cast<int>(x) - 128;
            int dy = static_cast<int>(y) - 96;

            if (dx * dx + dy * dy < 40 * 40) {
                std::fill(pixel, pixel + 3, uint8_t{255});
            } else if (y < 128) {
                std::copy(bars[x / 32], bars[x / 32] + 3, pixel);
            } else {
                std::fill(pixel, pixel + 3, static_cast<uint8_t>(x));
            }
        }
    }

    return image;
}

/**
 * @throws std::invalid_argument if frame_size is 0.
 */
Frames image_to_frames(const Image& image, std::size_t frame_size) {
    if (frame_size == 0) {
        throw std::invalid_argument("Image frame size must be greater than 0");
    }

    Frames frames((image.pixels.size() + frame_size - 1) / frame_size, Frame(frame_size));

    for (std::size_t i = 0; i < image.pixels.size(); i++) {
        frames[i / frame_size].setbyte(i % frame_size, image.pixels[i]);
    }

    return frames;
}

void write_frame(Image& image, std::size_t frame_index, const Frame& frame) {
    const std::size_t start = frame_index * frame.getsize();
    if (start >= image.pixels.size()) return;

    const std::size_t count = std::min(frame.getsize(), image.pixels.size() - start);
    std::copy(frame.data(), frame.data() + count, &image.pixels[start]);
}
