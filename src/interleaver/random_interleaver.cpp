#include "interleaver/random_interleaver.hpp"

#include <iostream>
#include <random>
#include <stdexcept>
#include <utility>

// TX and RX must use the same seed. Changing it changes the order of the bytes
static constexpr std::uint32_t SHUFFLE_SEED = 12345;

/**
 * @brief Compute the order in which the bytes of a frame are sent.
 *
 * The order looks random but is always the same for a given frame size, so the
 * receiver can compute it too.
 *
 * @param frame_size Number of bytes in the frame.
 * @return For each output byte, its index in the input frame.
 */
std::vector<std::size_t> RandomInterleaver::compute_indices(std::size_t frame_size) {
    std::vector<std::size_t> indices(frame_size);

    for (std::size_t i = 0; i < frame_size; i++) {
        indices[i] = i;
    }

    // Fisher-Yates shuffle. Not std::shuffle: its result can change from one compiler to another
    std::mt19937 rng(SHUFFLE_SEED);

    for (std::size_t i = frame_size; i > 1; i--) {
        std::swap(indices[i - 1], indices[rng() % i]);
    }

    return indices;
}

/**
 * @brief Interleave one frame: output[i] = input[indices[i]].
 * @throws std::invalid_argument if there is not exactly one index per byte.
 * @throws std::out_of_range if an index is outside the frame.
 */
Frame RandomInterleaver::frame_interleave(const Frame& input, const std::vector<std::size_t>& indices) {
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
Frame RandomInterleaver::frame_deinterleave(const Frame& input, const std::vector<std::size_t>& indices) {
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
Frames RandomInterleaver::interleave(const Frames& input) {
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
Frames RandomInterleaver::deinterleave(const Frames& input) {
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
void RandomInterleaver::debug_print_indices(std::size_t frame_size) {
    std::cout << "Interleaver indices (size: " << frame_size << ") :";

    for (std::size_t index : compute_indices(frame_size)) {
        std::cout << " " << index;
    }

    std::cout << std::endl;
}
