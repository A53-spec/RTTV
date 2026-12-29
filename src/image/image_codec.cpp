#include "image/image_codec.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <numbers>
#include <stdexcept>

static const std::size_t SQUARE = 16;     // pixels
static const std::size_t FRAME_HEADER = 4; // bytes
static const std::size_t MIN_FRAME_SIZE = 32;

// A square is 6 blocks of 8 x 8 values: 4 for the light, then blue and red with half the resolution
static const std::size_t BLOCKS = 6;
using Block = std::array<float, 64>;
using Levels = std::array<std::array<int, 64>, BLOCKS>; // rounded frequencies, the lowest first

// How much each frequency can be rounded, from the JPEG standard
static const int LIGHT_STEPS[64] = {
    16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,
    14, 13, 16, 24, 40,  57,  69,  56,  14, 17, 22, 29, 51,  87,  80,  62,
    18, 22, 37, 56, 68,  109, 103, 77,  24, 35, 55, 64, 81,  104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
static const int COLOR_STEPS[64] = {
    17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99, 47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};

static float step_size(std::size_t block, std::size_t frequency, int quality) {
    const int base = block < 4 ? LIGHT_STEPS[frequency] : COLOR_STEPS[frequency];
    const int percent = quality < 50 ? 5000 / quality : 200 - 2 * quality;
    return static_cast<float>(std::clamp((base * percent + 50) / 100, 1, 255));
}

// Order of the frequencies: in diagonals, from the lowest to the highest
static const std::array<std::size_t, 64>& zigzag() {
    static const auto order = [] {
        std::array<std::size_t, 64> result{};
        std::size_t next = 0;
        for (std::size_t sum = 0; sum < 15; sum++) {
            for (std::size_t i = 0; i <= sum; i++) {
                const std::size_t row = sum % 2 ? i : sum - i;
                if (row < 8 && sum - row < 8) result[next++] = row * 8 + sum - row;
            }
        }
        return result;
    }();
    return order;
}

// --- Pixels <-> frequencies ---

// Discrete cosine transform of the rows then the columns, or the opposite transform
static Block transform(const Block& input, bool inverse) {
    static const Block cosines = [] {
        Block result;
        for (std::size_t f = 0; f < 8; f++) {
            for (std::size_t x = 0; x < 8; x++) {
                const float angle = static_cast<float>((2 * x + 1) * f) * std::numbers::pi_v<float> / 16;
                result[f * 8 + x] = std::cos(angle) * (f == 0 ? std::sqrt(0.125f) : 0.5f);
            }
        }
        return result;
    }();

    Block data = input;
    for (int pass = 0; pass < 2; pass++) {
        Block output{};
        for (std::size_t row = 0; row < 8; row++) {
            for (std::size_t i = 0; i < 8; i++) {
                float sum = 0;
                for (std::size_t j = 0; j < 8; j++) sum += data[row * 8 + j] * (inverse ? cosines[j * 8 + i] : cosines[i * 8 + j]);
                output[i * 8 + row] = sum; // rows and columns are exchanged for the next pass
            }
        }
        data = output;
    }
    return data;
}

static Levels read_square(const Image& image, std::size_t square, int quality) {
    const std::size_t per_row = (image.width + SQUARE - 1) / SQUARE;
    const std::size_t left = square % per_row * SQUARE;
    const std::size_t top = square / per_row * SQUARE;
    std::array<Block, BLOCKS> blocks{};

    for (std::size_t y = 0; y < SQUARE; y++) {
        for (std::size_t x = 0; x < SQUARE; x++) {
            // After the edge of the image, repeat the last pixel
            const std::size_t pixel = std::min(top + y, image.height - 1) * image.width + std::min(left + x, image.width - 1);
            const float r = image.pixels[pixel * 3];
            const float g = image.pixels[pixel * 3 + 1];
            const float b = image.pixels[pixel * 3 + 2];

            const float light = 0.299f * r + 0.587f * g + 0.114f * b;
            blocks[y / 8 * 2 + x / 8][y % 8 * 8 + x % 8] = light - 128;
            blocks[4][y / 2 * 8 + x / 2] += (b - light) * 0.564f / 4; // average of 4 pixels
            blocks[5][y / 2 * 8 + x / 2] += (r - light) * 0.713f / 4;
        }
    }

    Levels levels;
    for (std::size_t block = 0; block < BLOCKS; block++) {
        const Block frequencies = transform(blocks[block], false);
        for (std::size_t i = 0; i < 64; i++) {
            const std::size_t frequency = zigzag()[i];
            levels[block][i] = static_cast<int>(std::lround(frequencies[frequency] / step_size(block, frequency, quality)));
        }
    }
    return levels;
}

// Colors have half the resolution: mix the 4 closest values
static float read_color(const Block& block, std::size_t x, std::size_t y) {
    const float column = std::clamp((static_cast<float>(x) - 0.5f) / 2, 0.0f, 7.0f);
    const float row = std::clamp((static_cast<float>(y) - 0.5f) / 2, 0.0f, 7.0f);
    const std::size_t left = static_cast<std::size_t>(column), right = std::min<std::size_t>(left + 1, 7);
    const std::size_t top = static_cast<std::size_t>(row) * 8, bottom = std::min<std::size_t>(top + 8, 56);

    return std::lerp(std::lerp(block[top + left], block[top + right], column - std::floor(column)),
                     std::lerp(block[bottom + left], block[bottom + right], column - std::floor(column)), row - std::floor(row));
}

static void draw_square(Image& image, std::size_t square, const Levels& levels, int quality) {
    const std::size_t per_row = (image.width + SQUARE - 1) / SQUARE;
    const std::size_t left = square % per_row * SQUARE;
    const std::size_t top = square / per_row * SQUARE;

    std::array<Block, BLOCKS> blocks;
    for (std::size_t block = 0; block < BLOCKS; block++) {
        Block frequencies;
        for (std::size_t i = 0; i < 64; i++) {
            const std::size_t frequency = zigzag()[i];
            frequencies[frequency] = static_cast<float>(levels[block][i]) * step_size(block, frequency, quality);
        }
        blocks[block] = transform(frequencies, true);
    }

    auto to_byte = [](float value) { return static_cast<uint8_t>(std::clamp(value + 0.5f, 0.0f, 255.0f)); };
    for (std::size_t y = 0; y < SQUARE && top + y < image.height; y++) {
        for (std::size_t x = 0; x < SQUARE && left + x < image.width; x++) {
            const float light = blocks[y / 8 * 2 + x / 8][y % 8 * 8 + x % 8] + 128;
            const float blue = read_color(blocks[4], x, y);
            const float red = read_color(blocks[5], x, y);

            uint8_t* pixel = &image.pixels[((top + y) * image.width + left + x) * 3];
            pixel[0] = to_byte(light + 1.402f * red);
            pixel[1] = to_byte(light - 0.344f * blue - 0.714f * red);
            pixel[2] = to_byte(light + 1.772f * blue);
        }
    }
}

// --- Numbers <-> bits. Small numbers use fewer bits (Exp-Golomb code) ---

static const unsigned int MAX_NUMBER = 65535;

struct BitWriter {
    std::vector<bool> bits;

    // 0 -> 1, 1 -> 010, 2 -> 011, 3 -> 00100...
    void put(unsigned int value) {
        const int size = std::bit_width(value + 1);
        for (int i = 1; i < size; i++) bits.push_back(false);
        for (int i = size; i-- > 0;) bits.push_back(((value + 1) >> i) & 1);
    }

    // 0, 1, -1, 2, -2...
    void put_signed(int value) { put(static_cast<unsigned int>(value > 0 ? 2 * value - 1 : -2 * value)); }
};

struct BitReader {
    const Frame& frame;
    std::size_t position; // in bits
    bool failed = false;  // the end of the frame was reached, or a number is too big

    bool next() {
        if (position >= frame.getsize() * 8) {
            failed = true;
            return true;
        }
        const bool bit = frame.getbit(position / 8, position % 8);
        position++;
        return bit;
    }

    unsigned int get() {
        int zeros = 0;
        while (!next()) zeros++;
        if (zeros > 16) failed = true;
        if (failed) return 0;

        unsigned int value = 1;
        for (int i = 0; i < zeros; i++) value = value << 1 | next();
        if (value - 1 > MAX_NUMBER) failed = true;
        return value - 1;
    }

    int get_signed() {
        const int value = static_cast<int>(get());
        return value % 2 ? (value + 1) / 2 : -value / 2;
    }
};

// Average level of the last block of each kind (light, blue, red): the next one is often close
using Averages = std::array<int, 3>;

static std::size_t kind(std::size_t block) { return block < 4 ? 0 : block - 3; }

static void write_levels(BitWriter& writer, const Levels& levels, Averages& averages) {
    for (std::size_t block = 0; block < BLOCKS; block++) {
        int& average = averages[kind(block)];
        writer.put_signed(levels[block][0] - average);
        average = levels[block][0];

        // Most frequencies are 0 and are not written. Before each other one:
        // 0 = it is the next frequency, 1 = end of the block, n = n - 1 zeros are skipped
        unsigned int zeros = 0;
        for (std::size_t i = 1; i < 64; i++) {
            const int level = levels[block][i];
            if (level == 0) {
                zeros++;
                continue;
            }
            writer.put(zeros == 0 ? 0 : zeros + 1);
            writer.put(static_cast<unsigned int>(std::abs(level) - 1));
            writer.bits.push_back(level < 0);
            zeros = 0;
        }
        writer.put(1); // end of the block
    }
}

static bool read_levels(BitReader& reader, Levels& levels, Averages& averages) {
    levels = {};
    for (std::size_t block = 0; block < BLOCKS; block++) {
        int& average = averages[kind(block)];
        average = std::clamp(average + reader.get_signed(), -4096, 4096);
        levels[block][0] = average;

        std::size_t i = 0;
        while (true) {
            const unsigned int code = reader.get();
            if (reader.failed) return false;
            if (code == 1) break;
            i += std::max(code, 1u);
            if (i >= 64) return false;
            const int level = static_cast<int>(reader.get()) + 1;
            levels[block][i] = reader.next() ? -level : level;
        }
    }
    return !reader.failed;
}

// --- Frames ---

static std::size_t count_squares(const Image& image) {
    return ((image.width + SQUARE - 1) / SQUARE) * ((image.height + SQUARE - 1) / SQUARE);
}

/**
 * @throws std::invalid_argument if the quality is not from 1 to 100, if frame_size is less
 *         than 32, or if the image has more than 65536 squares.
 */
Frames compress_image(const Image& image, int quality, std::size_t frame_size) {
    const std::size_t squares = count_squares(image);
    if (quality < 1 || quality > 100) throw std::invalid_argument("Image quality must be from 1 to 100");
    if (frame_size < MIN_FRAME_SIZE) throw std::invalid_argument("Compressed frames need at least 32 bytes");
    if (squares > 65536) throw std::invalid_argument("Image is too big to be compressed");

    const std::size_t max_bits = (frame_size - FRAME_HEADER) * 8;
    Frames frames;
    std::size_t square = 0;

    while (square < squares) {
        const std::size_t first = square;
        BitWriter writer;
        Averages averages{};

        // Add squares until the frame is full
        while (square < squares && square - first < 255) {
            Levels levels = read_square(image, square, quality);
            BitWriter longer = writer;
            Averages next = averages;
            write_levels(longer, levels, next);

            // Too many details for a whole frame: remove the finest ones
            for (std::size_t kept = 64; square == first && longer.bits.size() > max_bits; kept--) {
                for (auto& block : levels) block[kept - 1] = 0;
                longer = writer;
                next = averages;
                write_levels(longer, levels, next);
            }
            if (longer.bits.size() > max_bits) break;

            writer = std::move(longer);
            averages = next;
            square++;
        }

        Frame frame(frame_size);
        frame[0] = static_cast<uint8_t>(first >> 8);
        frame[1] = static_cast<uint8_t>(first);
        frame[2] = static_cast<uint8_t>(square - first);
        frame[3] = static_cast<uint8_t>(quality);
        for (std::size_t i = 0; i < writer.bits.size(); i++) frame.setbit(FRAME_HEADER + i / 8, i % 8, writer.bits[i]);
        frames.push_back(std::move(frame));
    }

    return frames;
}

bool decompress_frame(Image& image, const Frame& frame) {
    if (frame.getsize() < MIN_FRAME_SIZE) return false;

    const std::size_t first = static_cast<std::size_t>(frame[0] << 8 | frame[1]);
    const std::size_t count = frame[2];
    const int quality = frame[3];
    if (quality < 1 || quality > 100 || first + count > count_squares(image)) return false;

    BitReader reader{frame, FRAME_HEADER * 8};
    Averages averages{};
    Levels levels;
    for (std::size_t i = 0; i < count; i++) {
        if (!read_levels(reader, levels, averages)) return false;
        draw_square(image, first + i, levels, quality);
    }
    return true;
}
