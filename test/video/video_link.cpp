#include "video/video_link.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <thread>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static const std::string FILE_NAME = "video_link_test.mkv";

struct Result {
    int pictures = 0;
    double difference = 0; // of the last picture with the last one sent
    double seconds = 0;    // sent
};

// Send a video faster than in reality. One packet is lost every lost_every packets
static Result send(double speed, int lost_every, double max_time, bool repeat) {
    VideoSender sender(FILE_NAME);
    VideoReceiver receiver;
    receiver.set_rate(video_rate(speed));
    Image sent;
    Image shown;
    Result result;
    double now = 1;
    double bits = 0;

    // Continue a bit after the end, to show the last pictures
    for (double after = 0; after < 8;) {
        const bool sending = !sender.finished() && sender.get_time() < max_time;
        const double step = 192 * 8 / (speed * 1000);
        now += step;
        if (!sending) after += step;
        for (int i = 0; i < 8; i++) { // several refreshes between two packets
            std::this_thread::sleep_for(std::chrono::duration<double>(step / 32));
            sender.work();
        }

        if (sending) {
            static uint16_t index = 65000; // goes back to 0 during the test
            const Frame packet = sender.next_packet(192, speed, repeat);
            bits += packet[1] * 8;
            if (auto picture = sender.take_picture()) sent = *picture;
            index++;
            if (lost_every == 0 || index % lost_every != 0) receiver.add(index, packet);
        }
        while (auto picture = receiver.next(now)) {
            shown = *picture;
            result.pictures++;
        }
    }

    result.seconds = sender.get_time();
    CHECK(shown.pixels.size() == sent.pixels.size() && !shown.pixels.empty());
    for (std::size_t i = 0; i < shown.pixels.size() && i < sent.pixels.size(); i++) result.difference += std::abs(shown.pixels[i] - sent.pixels[i]);
    result.difference /= static_cast<double>(std::max<std::size_t>(shown.pixels.size(), 1));
    std::printf("%.0f kbit/s, %d pictures in %.1f s, difference %.1f, %.1f kbit/s used\n",
                speed, result.pictures, result.seconds, result.difference, bits / result.seconds / 1000);
    return result;
}

int main() {
    if (std::system("ffmpeg -version > /dev/null 2>&1") != 0) {
        std::printf("Skipped: ffmpeg is not installed\n");
        return 0;
    }

    // 4 seconds of a moving test picture: 40 pictures at 10 per second
    const std::string command = "ffmpeg -loglevel error -y -f lavfi -i testsrc=size=320x240:rate=25:duration=4 -c:v ffv1 " + FILE_NAME;
    CHECK(std::system(command.c_str()) == 0);
    const auto first = read_first_picture(FILE_NAME);
    CHECK(first && first->width == VIDEO_WIDTH && first->height == VIDEO_HEIGHT);

    CHECK(is_video(FILE_NAME));

    // Everything arrives, then the sender stops
    const Result all = send(26, 0, 100, false);
    CHECK(all.pictures >= 34 && all.pictures <= 39); // the last ones can stay in the decoder
    CHECK(all.difference < 12);
    CHECK(all.seconds > 3 && all.seconds < 8);

    // Lost packets: the video stops for a moment, then continues
    const Result lossy = send(26, 20, 16, true);
    CHECK(lossy.pictures >= 16 && lossy.pictures < 140);

    // Starts again at the end
    const Result twice = send(40, 0, 9, true);
    CHECK(twice.pictures > 60);

    // Slow link: 5 pictures per second
    const Result slow = send(7, 0, 100, false);
    CHECK(slow.pictures >= 14 && slow.pictures <= 20);

    // Very slow link, with a packet every half second: 2 pictures per second must still arrive
    const Result slowest = send(3, 0, 16, true);
    CHECK(slowest.pictures >= 26 && slowest.pictures <= 34);

    std::remove(FILE_NAME.c_str());
    CHECK(save_png(*first, "video_link_test.png").has_value());
    CHECK(!is_video("video_link_test.png")); // a single picture
    std::remove("video_link_test.png");
    CHECK(!read_first_picture("does_not_exist.mp4"));

    // A program that does not exist, and one that stops too early
    bool threw = false;
    try { Process process({"this_program_does_not_exist"}); } catch (const std::runtime_error&) { threw = true; }
    CHECK(threw);
    Process stopped({"true"});
    Bytes output;
    for (int i = 0; i < 200 && !stopped.finished(); i++) {
        stopped.write(Bytes(100000));
        stopped.read(output, 1000);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK(stopped.finished() && output.empty());

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
