#pragma once

#include "signal/frame.hpp"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

/**
 * @brief Colour picture: 3 bytes per pixel (red, green, blue), row by row from the top.
 */
struct Image {
    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<uint8_t> pixels;

    Image() = default;
    Image(std::size_t width, std::size_t height); // black
};

// Read a picture file (PNG, JPEG, BMP...). It is made smaller if a side is longer than max_side
std::expected<Image, std::string> load_image(const std::string& filename, std::size_t max_side);

// Write a PNG file. Replaces the file if it exists
std::expected<void, std::string> save_png(const Image& image, const std::string& filename);

// Built-in picture, used before a file is loaded
Image test_image();

// Cut an image into frames. The last one is padded with zeros
Frames image_to_frames(const Image& image, std::size_t frame_size);

// Put one frame at its place in an image. Bytes after the end are ignored
void write_frame(Image& image, std::size_t frame_index, const Frame& frame);
