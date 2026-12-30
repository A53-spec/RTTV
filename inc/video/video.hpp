#pragma once

#include "image/image.hpp"
#include "video/process.hpp"

#include <expected>
#include <optional>
#include <string>
#include <vector>

// All the video work is done by ffmpeg, in 3 separate programs:
// file -> pictures, pictures -> AV1, AV1 -> pictures

static constexpr std::size_t VIDEO_WIDTH = 160;
static constexpr std::size_t VIDEO_HEIGHT = 120;
static constexpr int VIDEO_RATE = 10; // pictures per second read from the file

// Pictures sent per second, for a link speed in kbit/s. TX and RX both use this
int video_rate(double speed);

using Bytes = std::vector<uint8_t>;

/**
 * @class VideoSource
 * @brief Gives the pictures of a video file, with black borders to keep the proportions.
 */
class VideoSource {
    public:
        explicit VideoSource(const std::string& filename);

        std::optional<Image> next(); // nothing if no picture is ready
        bool finished() const;
    private:
        Process process;
        Bytes bytes;
};

// First picture of a video. Waits for it, and gives an error if the file is not a video
std::expected<Image, std::string> read_first_picture(const std::string& filename);

// False for a file with a single picture
bool is_video(const std::string& filename);

/**
 * @class VideoEncoder
 * @brief Pictures -> AV1. The first picture, then one out of 20, can be decoded alone.
 *        The others only hold what has changed.
 */
class VideoEncoder {
    public:
        VideoEncoder(int kbits, int rate); // both per second

        void add(const Image& picture);
        void finish();            // no more pictures
        std::vector<Bytes> read(); // the compressed pictures that are ready

        void work() { process.flush(); } // give it the pictures that are waiting
        bool busy() const;        // it still has pictures to read
        bool finished() const { return process.finished(); }
    private:
        Process process;
        Bytes bytes;
        bool header_read = false;
};

// Can this compressed picture be decoded without the previous ones?
bool is_full_picture(const Bytes& compressed);

/**
 * @class VideoDecoder
 * @brief AV1 -> pictures. The first one must be a full picture. When one is missing, nothing
 *        comes out until the next full picture. The last few stay inside until others are added.
 */
class VideoDecoder {
    public:
        VideoDecoder();

        void add(const Bytes& compressed);
        std::optional<Image> next(); // nothing if no picture is ready
        bool finished() const { return process.finished(); }
    private:
        Process process;
        Bytes bytes;
        uint32_t added = 0;
};
