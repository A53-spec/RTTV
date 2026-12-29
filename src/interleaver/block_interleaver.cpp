#include "interleaver/block_interleaver.hpp"

#include <iostream>
#include <stdexcept>

/**
 * @brief Compute the order in which the bytes of a frame are sent.
 *
 * The bytes are written row by row in a block that is as square as possible,
 * then read column by column. Example for 10 bytes (3 rows, 4 columns):
 *
 *     0 1 2 3
 *     4 5 6 7      ->  0 4 8 1 5 9 2 6 3 7
 *     8 9
 *
 * @param frame_size Number of bytes in the frame.
 * @return For each output byte, its index in the input frame.
 */
std::vector<std::size_t> BlockInterleaver::compute_indices(std::size_t frame_size) {
    // rows = integer square root of frame_size, at least 1
    std::size_t rows = 1;
    while ((rows + 1) * (rows + 1) <= frame_size) {
        rows++;
    }

    std::size_t cols = (frame_size + rows - 1) / rows;

    std::vector<std::size_t> indices;
    indices.reserve(frame_size);

    for (std::size_t c = 0; c < cols; c++) {
        for (std::size_t r = 0; r < rows; r++) {
            std::size_t index = r * cols + c;

            // The last row can be incomplete
            if (index < frame_size) {
                indices.push_back(index);
            }
        }
    }

    return indices;
}

/**
 * @brief Interleave one frame: output[i] = input[indices[i]].
 * @throws std::invalid_argument if there is not exactly one index per byte.
 * @throws std::out_of_range if an index is outside the frame.
 */
Frame BlockInterleaver::frame_interleave(const Frame& input, const std::vector<std::size_t>& indices) {
    if (indices.size() != input.getsize()) {
        throw std::invalid_argument("Interleaver needs one index per byte of the frame");
    }

    Frame output(input.getsize());

    for (std::size_t i = 0; i < input.getsize(); i++) {
        output[i] = input[indices[i]];
    }

    return output;
}

/**
 * @brief Undo frame_interleave() done with the same indices: output[indices[i]] = input[i].
 * @throws std::invalid_argument if there is not exactly one index per byte.
 * @throws std::out_of_range if an index is outside the frame.
 */
Frame BlockInterleaver::frame_deinterleave(const Frame& input, const std::vector<std::size_t>& indices) {
    if (indices.size() != input.getsize()) {
        throw std::invalid_argument("Deinterleaver needs one index per byte of the frame");
    }

    Frame output(input.getsize());

    for (std::size_t i = 0; i < input.getsize(); i++) {
        output[indices[i]] = input[i];
    }

    return output;
}

/**
 * @brief Interleave each frame on its own. The frames can have different sizes.
 */
Frames BlockInterleaver::interleave(const Frames& input) {
    Frames output;
    output.reserve(input.size());

    for (const Frame& frame : input) {
        output.push_back(frame_interleave(frame, compute_indices(frame.getsize())));
    }

    return output;
}

/**
 * @brief Undo interleave().
 */
Frames BlockInterleaver::deinterleave(const Frames& input) {
    Frames output;
    output.reserve(input.size());

    for (const Frame& frame : input) {
        output.push_back(frame_deinterleave(frame, compute_indices(frame.getsize())));
    }

    return output;
}

/**
 * @brief Print the indices used for a frame size, for debugging.
 */
void BlockInterleaver::debug_print_indices(std::size_t frame_size) {
    std::cout << "Interleaver indices (size: " << frame_size << ") :";

    for (std::size_t index : compute_indices(frame_size)) {
        std::cout << " " << index;
    }

    std::cout << std::endl;
}
