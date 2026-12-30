#include "link/packet_receiver.hpp"
#include "signal/pulse_shaper.hpp"
#include "signal/upconverter.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static const double CARRIER = 10000.0 / 48000.0;
static const int PACKETS = 12;

static Frames data;

// Sound of PACKETS packets, with some silence before and after
static std::vector<float> make_sound(CoderSettings settings) {
    const PulseShaper shaper;
    Upconverter upconverter(CARRIER);
    std::vector<float> sound(1234);

    for (int i = 0; i < PACKETS; i++) {
        const IQ symbols = make_packet({settings, 256, 192, static_cast<uint16_t>(i)}, data[static_cast<std::size_t>(i)]);
        const auto part = upconverter.convert(shaper.shape(symbols), symbols.getsize() * PulseShaper::SAMPLES_PER_SYMBOL);
        sound.insert(sound.end(), part.begin(), part.end());
    }
    const auto tail = upconverter.finish();
    sound.insert(sound.end(), tail.begin(), tail.end());
    sound.resize(sound.size() + 2000);
    return sound;
}

static void add_noise(std::vector<float>& sound, float amplitude) {
    std::mt19937 rng(1);
    std::normal_distribution<float> noise(0, amplitude);
    for (float& value : sound) value += noise(rng);
}

// Same sound played by a sound card that is a bit too fast or too slow
static std::vector<float> change_speed(const std::vector<float>& sound, double speed) {
    std::vector<float> result;
    for (double t = 40; t < static_cast<double>(sound.size()) - 40; t += speed) {
        const int middle = static_cast<int>(t);
        double sum = 0;
        for (int i = middle - 31; i <= middle + 32; i++) {
            const double x = t - i;
            const double pi = 3.14159265358979;
            const double sinc = std::abs(x) < 1e-9 ? 1 : std::sin(pi * x) / (pi * x);
            sum += sound[static_cast<std::size_t>(i)] * sinc * (0.5 + 0.5 * std::cos(pi * x / 33));
        }
        result.push_back(static_cast<float>(sum));
    }
    return result;
}

// Decode a sound given in small parts, as the microphone does. Returns the number of right frames
static int receive(const std::vector<float>& sound, CoderSettings settings, std::size_t part_size = 800) {
    PacketReceiver receiver(CARRIER);
    int right = 0;
    float worst = 1000;

    for (std::size_t start = 0; start < sound.size(); start += part_size) {
        const auto first = sound.begin() + static_cast<std::ptrdiff_t>(start);
        const auto last = sound.begin() + static_cast<std::ptrdiff_t>(std::min(start + part_size, sound.size()));

        for (const ReceivedPacket& packet : receiver.process({first, last})) {
            const PacketHeader& header = packet.header;
            const bool same = header.frame_index < PACKETS && packet.data == data[header.frame_index];
            CHECK(packet.intact == same);
            CHECK(header.settings.qam_order == settings.qam_order && header.settings.interleaver == settings.interleaver);
            CHECK(header.settings.fec == settings.fec);
            CHECK(header.settings.scrambler == settings.scrambler && header.width == 256 && header.height == 192);
            right += same;
            worst = std::min(worst, packet.quality);
        }
    }

    std::printf("%u-QAM, FEC %d: %d of %d, quality %.1f dB\n", settings.qam_order, static_cast<int>(settings.fec), right, PACKETS, worst);
    return right;
}

int main() {
    for (int i = 0; i < PACKETS; i++) {
        data.push_back(Frame(PACKET_DATA_SIZE));
        data.back().fill_random();
    }

    // Known checksum, and the header
    const Frame digits(std::vector<uint8_t>{'1', '2', '3', '4', '5', '6', '7', '8', '9'});
    CHECK(crc16(digits.data(), 9) == 0x29B1);
    const PacketHeader header = {{4096, InterleaverType::Random, false, FecType::Ldpc12}, 640, 480, 12345, 54321, DataType::Video, 200};
    Frame bytes = write_header(header);
    const auto copy = read_header(bytes);
    CHECK(copy && copy->settings.qam_order == 4096 && copy->settings.interleaver == InterleaverType::Random && !copy->settings.scrambler
          && copy->settings.fec == FecType::Ldpc12);
    CHECK(copy && copy->width == 640 && copy->height == 480 && copy->frame_index == 12345 && copy->frame_count == 54321 && copy->type == DataType::Video && copy->packets == 200 && *copy == header);
    CHECK(read_header(write_header({}))->type == DataType::Pixels);
    for (unsigned int order : {4, 4096}) {
        for (int i = 0; i < FEC_COUNT; i++) {
            const auto read = read_header(write_header({{order, InterleaverType::Random, true, static_cast<FecType>(i)}}));
            CHECK(read && read->settings.qam_order == order && read->settings.fec == static_cast<FecType>(i) && read->settings.scrambler);
        }
    }
    CHECK(!read_header(write_header({{4, InterleaverType::None, true, static_cast<FecType>(FEC_COUNT)}})));
    bytes.setbit(5, 3, !bytes.getbit(5, 3));
    CHECK(!read_header(bytes));
    CHECK(!read_header(Frame(3)));

    // Perfect sound, all the modulations and settings
    for (unsigned int order : {4, 16, 64, 256, 1024, 4096}) {
        const CoderSettings settings = {order, InterleaverType::Random, true};
        CHECK(receive(make_sound(settings), settings) == PACKETS);
    }
    const CoderSettings plain = {16, InterleaverType::None, false};
    const std::vector<float> sound = make_sound(plain);
    CHECK(receive(sound, plain) == PACKETS);
    CHECK(receive(sound, plain, 7) == PACKETS);      // very small parts
    CHECK(receive(sound, plain, 1000000) == PACKETS); // all at once

    // Quiet, upside down, and starting in the middle of a packet
    std::vector<float> quiet = sound;
    for (float& value : quiet) value *= -0.01f;
    CHECK(receive(quiet, plain) == PACKETS);
    CHECK(receive({sound.begin() + 3000, sound.end()}, plain) == PACKETS - 1);

    // Noise, about 20 dB below the signal
    std::vector<float> noisy = sound;
    add_noise(noisy, 0.02f);
    CHECK(receive(noisy, plain) == PACKETS);

    // More noise: every error correction repairs what is lost without it
    const FecType codes[] = {FecType::Conv34, FecType::Ldpc34, FecType::Ldpc12};
    auto receive_noisy = [](unsigned int order, FecType fec, float noise) {
        const CoderSettings settings = {order, InterleaverType::Random, true, fec};
        std::vector<float> result = make_sound(settings);
        add_noise(result, noise);
        return receive(result, settings);
    };
    CHECK(receive_noisy(16, FecType::None, 0.05f) < PACKETS / 2);
    for (FecType fec : codes) CHECK(receive_noisy(16, fec, 0.05f) == PACKETS);
    CHECK(receive_noisy(16, FecType::Ldpc34, 0.09f) < PACKETS / 2);
    CHECK(receive_noisy(16, FecType::Ldpc12, 0.075f) >= PACKETS - 1);

    // All the modulations with error correction, and two sound cards with different speeds
    for (unsigned int order : {4, 64, 256, 1024, 4096}) {
        for (FecType fec : codes) CHECK(receive_noisy(order, fec, 0) == PACKETS);
    }
    const CoderSettings fast = {4096, InterleaverType::Random, true, FecType::Ldpc34};
    for (double speed : {1.00005, 0.99995}) CHECK(receive(change_speed(make_sound(fast), speed), fast) == PACKETS);

    // Repaired bits: none in a perfect sound, some with noise
    std::vector<float> repairable = make_sound({16, InterleaverType::Random, true, FecType::Ldpc34});
    for (const ReceivedPacket& packet : PacketReceiver(CARRIER).process(repairable)) CHECK(packet.intact && packet.repaired == 0);
    add_noise(repairable, 0.05f);
    for (const ReceivedPacket& packet : PacketReceiver(CARRIER).process(repairable)) {
        CHECK(packet.intact && packet.repaired > 0.001f && packet.repaired < 0.1f);
    }

    // Echoes: a strong one after 0.1 ms, and a weaker one after 0.4 ms
    std::vector<float> echo = sound;
    for (std::size_t i = 19; i < sound.size(); i++) echo[i] += 0.5f * sound[i - 5] - 0.2f * sound[i - 19];
    add_noise(echo, 0.005f);
    CHECK(receive(echo, plain) == PACKETS);

    // Two different sound cards: 100 parts per million is a bad case
    for (double speed : {1.0001, 0.9999}) CHECK(receive(change_speed(sound, speed), plain) == PACKETS);

    // Only noise or silence: nothing must be found
    std::vector<float> nothing(48000 * 5);
    CHECK(PacketReceiver(CARRIER).process(nothing).empty());
    add_noise(nothing, 0.1f);
    CHECK(PacketReceiver(CARRIER).process(nothing).empty());

    bool threw = false;
    try { make_packet({}, Frame(10)); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
