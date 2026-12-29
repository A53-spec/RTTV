#include "video/video.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <thread>

static const std::size_t PICTURE_BYTES = VIDEO_WIDTH * VIDEO_HEIGHT * 3;
static const std::string RATE = std::to_string(VIDEO_RATE);
static const std::string WIDTH = std::to_string(VIDEO_WIDTH);
static const std::string HEIGHT = std::to_string(VIDEO_HEIGHT);

// IVF, the simplest video file: a header, then [size 4][time 8][picture] for each picture
static const std::size_t IVF_HEADER = 32;
static const std::size_t IVF_PICTURE_HEADER = 12;

static std::vector<std::string> source_command(const std::string& filename) {
    const std::string size = WIDTH + ":" + HEIGHT;
    return {"ffmpeg", "-nostdin", "-loglevel", "quiet", "-i", "file:" + filename, "-map", "0:v:0",
            "-vf", "fps=" + RATE + ",scale=" + size + ":force_original_aspect_ratio=decrease,pad=" + size + ":-1:-1",
            "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1"};
}

int video_rate(double speed) {
    if (speed < 4) return 2;
    return speed < 10 ? 5 : VIDEO_RATE;
}

static std::vector<std::string> encoder_command(int kbits, int picture_rate) {
    // - lag-in-frames 0: each picture comes out immediately
    // - cpu-used: smaller is slower and nicer
    // - maxrate and bufsize: the size of the pictures changes as little as possible
    // - probesize: do not wait for many pictures before starting
    const std::string rate = std::to_string(kbits) + "k";
    return {"ffmpeg", "-loglevel", "quiet", "-probesize", "32", "-analyzeduration", "0",
            "-f", "rawvideo", "-pix_fmt", "rgb24", "-video_size", WIDTH + "x" + HEIGHT, "-framerate", std::to_string(picture_rate), "-i", "pipe:0",
            "-c:v", "libaom-av1", "-usage", "good", "-cpu-used", "4", "-lag-in-frames", "0", "-threads", "1", "-pix_fmt", "yuv420p",
            "-b:v", rate, "-minrate", rate, "-maxrate", rate, "-bufsize", rate, "-g", "20",
            "-flush_packets", "1", "-f", "ivf", "pipe:1"};
}

static std::vector<std::string> decoder_command() {
    return {"ffmpeg", "-loglevel", "quiet", "-probesize", "32", "-analyzeduration", "0",
            "-flags", "low_delay+output_corrupt", "-threads", "1", "-c:v", "libdav1d", "-f", "ivf", "-i", "pipe:0",
            "-fps_mode", "passthrough", "-pix_fmt", "rgb24", "-s", WIDTH + "x" + HEIGHT, "-flush_packets", "1", "-f", "rawvideo", "pipe:1"};
}

// Read the next raw picture of a program
static std::optional<Image> next_picture(Process& process, Bytes& bytes) {
    process.read(bytes, PICTURE_BYTES);
    if (bytes.size() < PICTURE_BYTES) return {};

    Image picture(VIDEO_WIDTH, VIDEO_HEIGHT);
    const auto end = bytes.begin() + static_cast<std::ptrdiff_t>(PICTURE_BYTES);
    std::copy(bytes.begin(), end, picture.pixels.begin());
    bytes.erase(bytes.begin(), end);
    return picture;
}

// --- Source ---

VideoSource::VideoSource(const std::string& filename) : process(source_command(filename)) {}

std::optional<Image> VideoSource::next() { return next_picture(process, bytes); }

bool VideoSource::finished() const { return process.finished() && bytes.size() < PICTURE_BYTES; }

// Wait for the next picture. Nothing at the end, or after 5 seconds
static std::optional<Image> wait_picture(VideoSource& source) {
    for (int i = 0; i < 500 && !source.finished(); i++) {
        if (auto picture = source.next()) return picture;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return {};
}

std::expected<Image, std::string> read_first_picture(const std::string& filename) {
    try {
        VideoSource source(filename);
        if (auto picture = wait_picture(source)) return *picture;
    } catch (const std::runtime_error& error) {
        return std::unexpected(error.what());
    }
    return std::unexpected("Cannot read '" + filename + "' as an image or a video");
}

bool is_video(const std::string& filename) {
    try {
        VideoSource source(filename);
        return wait_picture(source) && wait_picture(source);
    } catch (const std::runtime_error&) {
        return false;
    }
}

// --- Encoder ---

VideoEncoder::VideoEncoder(int kbits, int rate) : process(encoder_command(kbits, rate)) {}

void VideoEncoder::add(const Image& picture) { process.write(picture.pixels); }

void VideoEncoder::finish() { process.close_input(); }

bool VideoEncoder::busy() const { return process.waiting() > PICTURE_BYTES; }

std::vector<Bytes> VideoEncoder::read() {
    process.read(bytes, bytes.size() + 65536);

    if (!header_read && bytes.size() >= IVF_HEADER) {
        bytes.erase(bytes.begin(), bytes.begin() + IVF_HEADER);
        header_read = true;
    }

    std::vector<Bytes> pictures;
    while (header_read && bytes.size() >= IVF_PICTURE_HEADER) {
        std::size_t size = 0;
        for (std::size_t i = 0; i < 4; i++) size |= static_cast<std::size_t>(bytes[i]) << (8 * i);
        if (bytes.size() < IVF_PICTURE_HEADER + size) break;

        const auto start = bytes.begin() + IVF_PICTURE_HEADER;
        pictures.emplace_back(start, start + static_cast<std::ptrdiff_t>(size));
        bytes.erase(bytes.begin(), start + static_cast<std::ptrdiff_t>(size));
    }
    return pictures;
}

// AV1 data starts with a separator (0x12 0x00). Then a full picture has the settings of the video (0x0A)
bool is_full_picture(const Bytes& compressed) {
    return compressed.size() > 3 && compressed[0] == 0x12 && compressed[1] == 0 && compressed[2] == 0x0A;
}

// --- Decoder ---

static void put_number(Bytes& bytes, uint64_t value, int size) {
    for (int i = 0; i < size; i++) bytes.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

VideoDecoder::VideoDecoder() : process(decoder_command()) {
    Bytes header = {'D', 'K', 'I', 'F', 0, 0, IVF_HEADER, 0, 'A', 'V', '0', '1'};
    put_number(header, VIDEO_WIDTH, 2);
    put_number(header, VIDEO_HEIGHT, 2);
    put_number(header, VIDEO_RATE, 4);
    put_number(header, 1, 4);
    put_number(header, 0, 8); // number of pictures: not known
    process.write(header);
}

void VideoDecoder::add(const Bytes& compressed) {
    Bytes picture;
    put_number(picture, compressed.size(), 4);
    put_number(picture, added++, 8);
    picture.insert(picture.end(), compressed.begin(), compressed.end());
    process.write(picture);
}

std::optional<Image> VideoDecoder::next() { return next_picture(process, bytes); }
