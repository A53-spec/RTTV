#include "video/video_link.hpp"

#include <algorithm>
#include <utility>

// --- TX ---

static const double ADVANCE = 0.5;      // seconds of video encoded in advance
static const double MAX_WAITING = 2;    // seconds of data waiting. After that, pictures are skipped
static const double USED_SPEED = 0.9;   // part of the link used by the video

VideoSender::VideoSender(const std::string& name) : filename(name), source(std::make_unique<VideoSource>(name)) {}

Frame VideoSender::next_packet(std::size_t frame_size, double speed, bool repeat) {
    const int wanted = std::max(static_cast<int>(speed * USED_SPEED), 1);
    if (wanted != kbits && !ended) {
        rate = video_rate(speed);
        encoder = std::make_unique<VideoEncoder>(wanted, rate); // it cannot change while it runs
        kbits = wanted;
    }

    // If the source is slow, do not read too many pictures at once later
    const double packet_time = static_cast<double>(frame_size) * 8 / (speed * 1000);
    time += packet_time;
    clock = std::min(clock + packet_time, static_cast<double>(pictures) / VIDEO_RATE + 1);

    while (!ended && !encoder->busy() && static_cast<double>(pictures) < (clock + ADVANCE) * VIDEO_RATE) {
        if (auto next = source->next()) {
            // On a slow link, only send some of the pictures
            const bool wanted_picture = pictures % static_cast<std::size_t>(VIDEO_RATE / rate) == 0;
            pictures++;
            if (wanted_picture && static_cast<double>(packer.waiting()) * 8 < MAX_WAITING * kbits * 1000) encoder->add(*next);
            picture = std::move(next);
            continue;
        }

        if (source->finished()) {
            if (repeat) {
                source = std::make_unique<VideoSource>(filename);
            } else {
                ended = true;
                encoder->finish();
            }
        }
        break; // ffmpeg needs more time
    }

    for (const Bytes& compressed : encoder->read()) packer.add(compressed);
    return packer.next(frame_size);
}

std::optional<Image> VideoSender::take_picture() { return std::exchange(picture, std::nullopt); }

bool VideoSender::finished() const { return ended && encoder->finished() && packer.waiting() == 0; }

// --- RX ---

static const double STOPPED = 0.5;        // seconds without packets: play what is left

void VideoReceiver::add(uint16_t index, const Frame& packet) {
    if (last_index && index != static_cast<uint16_t>(*last_index + 1)) unpacker.lost();
    last_index = index;
    last_arrival = 0; // the time is set in next()

    for (const Bytes& compressed : unpacker.add(packet)) {
        if (is_full_picture(compressed) && (!decoder || decoder->finished())) decoder = std::make_unique<VideoDecoder>();
        if (decoder) decoder->add(compressed);
    }
}

std::optional<Image> VideoReceiver::next(double now) {
    if (last_arrival == 0) last_arrival = now;
    if (decoder) {
        while (auto picture = decoder->next()) ready.push_back(std::move(*picture));
    }

    // Pictures needed to start. With many more, play a bit faster
    const std::size_t buffer = std::max<std::size_t>(static_cast<std::size_t>(rate) * 8 / 10, 4);
    if (!playing && (ready.size() >= buffer || now - last_arrival > STOPPED)) {
        playing = true;
        next_time = now;
    }
    if (ready.empty()) playing = false;
    if (!playing || now < next_time) return {};

    next_time = std::max(next_time, now - 0.1) + (ready.size() > 2 * buffer ? 0.8 : 1.0) / rate;
    Image picture = std::move(ready.front());
    ready.pop_front();
    return picture;
}
