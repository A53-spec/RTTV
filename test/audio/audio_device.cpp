#include "audio/audio_device.hpp"
#include <chrono>
#include <cstdio>
#include <thread>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static void wait_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// Uses a fake sound card: no sound is played or recorded
int main() {
    AudioDevice audio(true);
    CHECK(!audio.input_names().empty());
    CHECK(!audio.output_names().empty());

    // Nothing happens before the start
    CHECK(!audio.input_running() && !audio.output_running());
    CHECK(audio.read().empty());
    CHECK(audio.write({1, 2, 3}) == 0);
    CHECK(audio.queued() == 0);

    // The microphone gives samples in real time, silence here
    CHECK(audio.start_input().has_value());
    CHECK(audio.input_running());
    std::size_t heard = 0;
    bool silent = true;
    for (int i = 0; i < 30; i++) {
        wait_ms(10);
        for (float sample : audio.read()) {
            heard++;
            silent &= sample == 0;
        }
    }
    CHECK(heard > 4800 && heard < 48000); // 0.3 s is 14400, with a large margin for slow computers
    CHECK(silent);

    // The speaker plays what is in its buffer, which holds one second
    CHECK(audio.start_output(0).has_value());
    CHECK(audio.output_running());
    CHECK(audio.write(std::vector<float>(24000)) == 24000);
    const std::size_t before = audio.queued();
    CHECK(before > 0 && before <= 24000);
    wait_ms(200);
    CHECK(audio.queued() < before);
    const std::size_t written = audio.write(std::vector<float>(200000));
    CHECK(written > 0 && written <= 48000);

    // Stop, and start again with an empty buffer
    audio.stop_output();
    audio.stop_input();
    CHECK(!audio.input_running() && !audio.output_running());
    CHECK(audio.read().empty() && audio.queued() == 0);
    CHECK(audio.start_output().has_value());
    CHECK(audio.queued() == 0);

    // Devices that do not exist
    CHECK(!audio.start_input(1000).has_value());
    CHECK(!audio.start_input(-5).has_value());
    CHECK(!audio.input_running());

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
