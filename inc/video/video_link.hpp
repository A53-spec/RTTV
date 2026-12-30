#pragma once

#include "video/video.hpp"
#include "video/video_packer.hpp"

#include <deque>
#include <memory>

/**
 * @class VideoSender
 * @brief Video file -> data of the packets, at the speed of the link.
 */
class VideoSender {
    public:
        // Throws std::runtime_error if ffmpeg is not installed
        explicit VideoSender(const std::string& filename);

        // Prepares the next pictures. Call it at every refresh: a slow link has few packets
        void work();

        // speed: what the link can send, in kbit/s. The video uses a bit less.
        // Without data ready, the packet is empty. With repeat, the video starts again at its end
        Frame next_packet(std::size_t frame_size, double speed, bool repeat);

        std::optional<Image> take_picture(); // last picture of the file, given once
        double get_time() const { return time; } // seconds sent
        bool finished() const;
    private:
        std::string filename;
        int kbits = 0; // of the encoder
        int rate = VIDEO_RATE;
        std::unique_ptr<VideoSource> source;
        std::unique_ptr<VideoEncoder> encoder;
        std::deque<Image> prepared; // read from the source, not encoded yet
        VideoPacker packer;
        std::optional<Image> picture;
        double time = 0;
        double clock = 0;         // like time, but waits for a slow source
        std::size_t pictures = 0; // read from the source
        bool ended = false;
};

/**
 * @class VideoReceiver
 * @brief Data of the packets -> pictures to show.
 *
 * Big pictures take longer to arrive: some pictures are kept in advance, to show them
 * at a regular speed.
 */
class VideoReceiver {
    public:
        // index: number of the packet, to find the missing ones. Only give intact packets
        void add(uint16_t index, const Frame& packet);

        // Picture to show at this time (seconds), nothing if it is not time for a new one
        std::optional<Image> next(double now);
        void set_rate(int pictures_per_second) { rate = pictures_per_second; }
    private:
        VideoUnpacker unpacker;
        std::unique_ptr<VideoDecoder> decoder; // starts at the first full picture
        std::deque<Image> ready;
        std::optional<uint16_t> last_index;
        int rate = VIDEO_RATE;
        bool playing = false;
        double next_time = 0;
        double last_arrival = 0;
};
