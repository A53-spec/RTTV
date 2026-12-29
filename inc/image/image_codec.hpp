#pragma once

#include "image/image.hpp"

/*
 * Image compression, close to JPEG: the image is cut into squares of 16 x 16 pixels, and the
 * details that the eye does not see well are removed.
 *
 * Each frame holds whole squares and can be decoded alone, so a lost frame is only a small hole:
 *
 *     first square (2 bytes) | number of squares (1 byte) | quality (1 byte) | squares
 */

// quality: from 1 (small) to 100 (good). All the frames have frame_size bytes
Frames compress_image(const Image& image, int quality, std::size_t frame_size);

// Draw the squares of one frame on an image that already has the right size.
// Returns false if the frame is damaged: some squares can be missing or wrong
bool decompress_frame(Image& image, const Frame& frame);
