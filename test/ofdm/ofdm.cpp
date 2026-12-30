#include "link/packet_receiver.hpp"
#include "link/transmitter.hpp"
#include "ofdm/ofdm_receiver.hpp"
#include "signal/spectrum.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <numbers>
#include <random>
#include <set>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

using Sound = std::vector<float>;
static const int PACKETS = 24; // more than one training, for every modulation

static Frames data;
static OfdmSettings ofdm; // used by all the functions

static Sound make_sound(CoderSettings settings, Waveform waveform = Waveform::Ofdm) {
    Transmitter transmitter(waveform, ofdm);
    Sound sound(1234);
    auto add = [&](const Sound& part) { sound.insert(sound.end(), part.begin(), part.end()); };
    for (int i = 0; i < PACKETS; i++) {
        add(transmitter.send({settings, 256, 192, static_cast<uint16_t>(i)}, data[static_cast<std::size_t>(i)]));
    }
    add(transmitter.finish());
    sound.resize(sound.size() + 3000);
    return sound;
}

// snr: signal / noise in the 3 kHz of the signal, in dB
static Sound add_noise(Sound sound, double snr) {
    double power = 0;
    for (float value : sound) power += value * value / static_cast<double>(sound.size());
    std::mt19937 rng(1);
    std::normal_distribution<float> noise(0, static_cast<float>(std::sqrt(power / std::pow(10, snr / 10) * 8)));
    for (float& value : sound) value += noise(rng);
    return sound;
}

// Each echo: delay in samples and level
static Sound add_echoes(const Sound& sound, const std::vector<std::pair<std::size_t, float>>& echoes) {
    Sound result = sound;
    for (auto [delay, level] : echoes) {
        for (std::size_t i = delay; i < sound.size(); i++) result[i] += level * sound[i - delay];
    }
    return result;
}

// Same sound played by a sound card that is a bit too fast or too slow
static Sound change_speed(const Sound& sound, double speed) {
    Sound result;
    for (double t = 40; t < static_cast<double>(sound.size()) - 40; t += speed) {
        const int middle = static_cast<int>(t);
        double sum = 0;
        for (int i = middle - 31; i <= middle + 32; i++) {
            const double x = std::numbers::pi * (t - i);
            const double sinc = std::abs(x) < 1e-9 ? 1 : std::sin(x) / x;
            sum += sound[static_cast<std::size_t>(i)] * sinc * (0.5 + 0.5 * std::cos(x / 33));
        }
        result.push_back(static_cast<float>(sum));
    }
    return result;
}

// Give the sound in small parts, as the microphone does. Returns the number of right packets
static int receive(const char* name, const Sound& sound, CoderSettings settings, std::size_t part_size = 800) {
    OfdmReceiver receiver(ofdm);
    int right = 0;
    float worst = 1000;
    for (std::size_t start = 0; start < sound.size(); start += part_size) {
        const auto first = sound.begin() + static_cast<std::ptrdiff_t>(start);
        for (const ReceivedPacket& packet : receiver.process({first, first + static_cast<std::ptrdiff_t>(std::min(part_size, sound.size() - start))})) {
            const bool same = packet.header.frame_index < PACKETS && packet.data == data[packet.header.frame_index];
            CHECK(packet.intact == same);
            CHECK(packet.header.settings.qam_order == settings.qam_order && packet.header.settings.fec == settings.fec);
            right += same;
            worst = std::min(worst, packet.quality);
        }
    }
    std::printf("%s, %u-QAM, FEC %d: %d of %d, quality %.1f dB\n", name, settings.qam_order, static_cast<int>(settings.fec), right, PACKETS, worst);
    return right;
}

int main() {
    for (int i = 0; i < PACKETS; i++) {
        data.push_back(Frame(PACKET_DATA_SIZE));
        data.back().fill_random();
    }
    auto with = [](unsigned int order, FecType fec) { return CoderSettings{order, InterleaverType::Block, true, fec}; };

    // The plan is right for any settings: every carrier is used once
    for (std::size_t fft_size : {128, 256, 512, 1024, 2048, 4096}) {
        for (std::size_t carriers : {0, 17, 64, 100, 511, 5000}) {
            for (std::size_t pilots : {0, 7, 28, 5000}) {
                const OfdmSettings settings = OfdmSettings{100, carriers, pilots, fft_size}.limited();
                CHECK(settings == settings.limited());
                const OfdmPlan plan(settings);
                std::set<std::size_t> used(plan.data_carriers.begin(), plan.data_carriers.end());
                CHECK(used.size() == plan.data_carriers.size() && used.size() == settings.carriers - settings.pilots);
                CHECK(std::none_of(used.begin(), used.end(), [&](std::size_t carrier) { return plan.is_pilot[carrier]; }));
                std::set<std::size_t> places(plan.block_order.begin(), plan.block_order.end());
                CHECK(places.size() == plan.block_symbols * plan.data_carriers.size() && *places.rbegin() == places.size() - 1);
                CHECK(settings.center - settings.bandwidth() / 2 >= 299 && settings.bandwidth() <= 4500);
            }
        }
    }
    bool threw = false;
    try { OfdmPlan plan({.center = 0}); } catch (const std::invalid_argument&) { threw = true; }
    CHECK(threw);
    CHECK((OfdmSettings{} == OfdmSettings{}.limited()));

    // Different settings
    const CoderSettings common = with(16, FecType::Ldpc34);
    for (OfdmSettings settings : {OfdmSettings{1800, 127, 14, 256}, {600, 16, 4, 128}, {15000, 96, 32, 128}, {5000, 383, 20, 512}, {4000, 768, 28, 1024}, {3000, 200, 4, 1024}, {4000, 1535, 40, 2048}, {4000, 2047, 112, 4096}}) {
        ofdm = settings.limited();
        std::printf("%.0f Hz, %zu carriers, %zu pilots, FFT %zu: ", ofdm.center, ofdm.carriers, ofdm.pilots, ofdm.fft_size);
        CHECK(receive("", add_noise(make_sound(common), 25), common) == PACKETS);
    }

    // Main tests with the settings for a radio, then in a room with the default ones
    ofdm = {1800, 127, 14, 256};

    // Bandwidth: 99 % of the power in 3 kHz, and almost nothing further away
    const CoderSettings normal = with(16, FecType::Ldpc34);
    const Sound sound = make_sound(normal);
    IQ signal(sound.size());
    for (std::size_t i = 0; i < sound.size(); i++) signal.set_i(i, sound[i]);
    const std::vector<float> power = power_spectrum(signal, 4096);
    double inside = 0, total = 0, far = 0;
    for (std::size_t i = 2048; i < 4096; i++) {
        const double frequency = static_cast<double>(i - 2048) * SOUND_RATE / 4096;
        total += power[i];
        if (std::abs(frequency - 1800) <= 1500) inside += power[i];
        if (std::abs(frequency - 1800) > 1700) far += power[i];
    }
    std::printf("Power in 3 kHz: %.2f %%, further than 1.7 kHz from the center: %.1f dB\n", 100 * inside / total, 10 * std::log10(far / total));
    CHECK(inside / total > 0.99);
    CHECK(far / total < 1e-3);
    CHECK(std::all_of(sound.begin(), sound.end(), [](float value) { return std::abs(value) <= 0.9f; }));

    // Perfect sound, all the modulations and error corrections
    for (unsigned int modulation : {4, 16, 64, 256, 1024, 4096}) {
        for (FecType fec : {FecType::None, FecType::Conv34, FecType::Ldpc34, FecType::Ldpc12}) {
            if (modulation > 64 && fec == FecType::None) continue; // a single cut peak damages all the packets of the block
            CHECK(receive("Perfect", make_sound(with(modulation, fec)), with(modulation, fec)) >= PACKETS - 1);
        }
    }
    CHECK(receive("Small parts", sound, normal, 7) == PACKETS);
    CHECK(receive("All at once", sound, normal, 10000000) == PACKETS);

    // Quiet and upside down. Starting in the middle: the packets before the next training are lost
    Sound quiet = sound;
    for (float& value : quiet) value *= -0.01f;
    CHECK(receive("Quiet", quiet, normal) == PACKETS);
    const int late = receive("Late", {sound.begin() + 20000, sound.end()}, normal);
    CHECK(late >= PACKETS / 3 && late < PACKETS);

    // Two transmissions, one after the other
    Sound twice = sound;
    twice.insert(twice.end(), sound.begin(), sound.end());
    CHECK(receive("Twice", twice, normal) == 2 * PACKETS);

    // Noise
    CHECK(receive("Noise 14 dB", add_noise(sound, 14), normal) == PACKETS);
    const CoderSettings strong = with(4, FecType::Ldpc12);
    CHECK(receive("Noise 8 dB", add_noise(make_sound(strong), 8), strong) >= PACKETS - 1);

    // Echoes up to 8 ms, almost as loud as the sound. The other waveform receives nothing
    const std::vector<std::pair<std::size_t, float>> echoes = {{100, 0.7f}, {230, -0.5f}, {380, 0.6f}};
    CHECK(receive("Echoes", add_noise(add_echoes(sound, echoes), 25), normal) == PACKETS);
    int other = 0;
    for (const auto& packet : PacketReceiver(SINGLE_CARRIER_CENTER / SOUND_RATE).process(add_echoes(make_sound(normal, Waveform::SingleCarrier), echoes))) {
        other += packet.intact;
    }
    CHECK(other == 0);

    // A speaker with weak low frequencies, in a room with 0.3 s of echo as loud as the sound
    ofdm = {};
    const CoderSettings room = with(16, FecType::Ldpc12);
    Sound weak = make_sound(room);
    for (int pass = 0; pass < 4; pass++) {
        float last_input = 0;
        float output = 0;
        for (float& value : weak) {
            output = 0.9f * (output + value - last_input); // removes what is below 800 Hz
            last_input = value;
            value = output;
        }
    }
    std::mt19937 room_rng(1);
    std::normal_distribution<float> random(0, 1);
    std::vector<std::pair<std::size_t, float>> tail;
    float energy = 0;
    for (std::size_t delay = 10; delay < 10000; delay += 3) {
        tail.push_back({delay, random(room_rng) * std::exp(-6.9f * static_cast<float>(delay) / 14400)});
        energy += tail.back().second * tail.back().second;
    }
    for (auto& echo : tail) echo.second /= std::sqrt(energy);
    CHECK(receive("Room", add_noise(add_echoes(weak, tail), 25), room) >= PACKETS - 1);

    // Short and very loud noises, a bit less than one each second
    Sound door = make_sound(room);
    std::normal_distribution<float> slam(0, 1);
    for (std::size_t i = 30000; i < door.size(); i++) {
        if (i % 60000 < 5000) door[i] += slam(room_rng);
    }
    CHECK(receive("Short noises", door, room) == PACKETS);

    // The peaks are low enough: nothing is cut, and it is loud
    for (unsigned int modulation : {4, 16}) {
        const Sound loud = make_sound(with(modulation, FecType::Ldpc34));
        double level = 0;
        for (float value : loud) level += value * value / static_cast<double>(loud.size());
        CHECK(std::sqrt(level) > 0.28);
        CHECK(std::count_if(loud.begin(), loud.end(), [](float value) { return std::abs(value) >= 0.8999f; }) < 10);
    }

    // Two different sound cards with the default settings
    for (double speed : {1.0002, 0.9998}) {
        CHECK(receive("Speed", change_speed(make_sound(with(1024, FecType::Ldpc34)), speed), with(1024, FecType::Ldpc34)) >= PACKETS - 1);
    }
    ofdm = {1800, 127, 14, 256};

    // Two different sound cards: 100 parts per million is a bad case
    const CoderSettings fast = with(1024, FecType::Ldpc34);
    for (double speed : {1.0001, 0.9999}) CHECK(receive("Speed", change_speed(make_sound(fast), speed), fast) >= PACKETS - 1);

    // Each receiver ignores the other waveform, and finds nothing in noise or silence
    CHECK(OfdmReceiver(ofdm).process(make_sound(normal, Waveform::SingleCarrier)).empty());
    CHECK(PacketReceiver(SINGLE_CARRIER_CENTER / SOUND_RATE).process(sound).empty());
    Sound nothing(48000 * 10);
    CHECK(OfdmReceiver(ofdm).process(nothing).empty());
    OfdmReceiver silent(ofdm);
    CHECK(silent.get_levels().empty() && !silent.is_receiving() && silent.get_training_count() == 0);
    std::mt19937 rng(1);
    std::normal_distribution<float> noise(0, 0.1f);
    for (float& value : nothing) value = noise(rng);
    CHECK(silent.process(nothing).empty());
    CHECK(silent.get_training_count() == 0);
    OfdmReceiver listening(ofdm);
    CHECK(listening.process({sound.begin(), sound.begin() + 48000}).empty()); // the block is not complete
    CHECK(listening.is_receiving());
    listening.process({sound.begin() + 48000, sound.end()});
    CHECK(!listening.is_receiving() && listening.get_damaged_count() == 0);
    CHECK(listening.get_training_count() >= 2 && listening.get_levels().size() == ofdm.carriers && listening.get_noise().size() == ofdm.carriers);

    // The other rates, and the longest packet in a narrow band where it barely has room
    const OfdmSettings usual = ofdm;
    for (FecType fec : {FecType::Ldpc25, FecType::Ldpc23, FecType::Ldpc45, FecType::Ldpc89}) {
        CHECK(receive("Rates", add_noise(make_sound(with(16, fec)), 25), with(16, fec)) == PACKETS);
    }
    ofdm = {1500, 40, 6, 512};
    CHECK(receive("Narrow", add_noise(make_sound(with(4, FecType::Ldpc14)), 25), with(4, FecType::Ldpc14)) == PACKETS);

    // The types of LDPC, and blocks of packets that do not follow each other
    ofdm = usual;
    for (LdpcType type : {LdpcType::Regular, LdpcType::Irregular, LdpcType::Long}) {
        CoderSettings each = with(64, FecType::Ldpc23);
        each.ldpc = type;
        CHECK(receive("Types", add_noise(make_sound(each), 25), each) == PACKETS);
        CHECK(packets_per_block(each, ofdm) >= 1);
    }
    Transmitter jumping(Waveform::Ofdm, ofdm);
    Sound jumps;
    const std::vector<int> order = {5, 6, 7, 0, 1, 7, 0, 3}; // 8 frames: 0 follows 7
    for (int i : order) {
        const Sound part = jumping.send({with(16, FecType::Ldpc12), 256, 192, static_cast<uint16_t>(i), 8}, data[static_cast<std::size_t>(i)]);
        jumps.insert(jumps.end(), part.begin(), part.end());
    }
    const Sound last_part = jumping.finish();
    jumps.insert(jumps.end(), last_part.begin(), last_part.end());
    jumps.resize(jumps.size() + 3000);
    std::vector<int> found;
    OfdmReceiver jump_receiver(ofdm);
    for (const ReceivedPacket& packet : jump_receiver.process(jumps)) {
        if (packet.intact && packet.data == data[packet.header.frame_index]) found.push_back(packet.header.frame_index);
    }
    CHECK(found == order && jump_receiver.get_training_count() == 3);

    // LDPC 1/4: the noise is as loud as the signal
    ofdm = OfdmSettings();
    CHECK(receive("Loud noise", add_noise(make_sound(with(4, FecType::Ldpc14)), 0.5), with(4, FecType::Ldpc14)) >= PACKETS - 2);

    // An echo that changes slowly, as when somebody moves: RX needs the second decoding
    const CoderSettings moving = with(16, FecType::Ldpc12);
    const Sound still = make_sound(moving);
    Sound moved = still;
    const Sound echo = change_speed(still, 1.00003); // 1 cm per second
    for (std::size_t i = 400; i < moved.size() && i - 400 < echo.size(); i++) moved[i] += 0.7f * echo[i - 400];
    moved = add_noise(moved, 22);
    OfdmReceiver second(ofdm);
    int intact = 0;
    int second_tries = 0;
    for (const ReceivedPacket& packet : second.process(moved)) {
        intact += packet.intact;
        second_tries += packet.second_try;
        CHECK(!packet.intact || packet.data == data[packet.header.frame_index]);
    }
    std::printf("Moving echo: %d of %d, %d with a second try\n", intact, PACKETS, second_tries);
    CHECK(intact == PACKETS && second_tries >= PACKETS / 4);
    ofdm = usual;

    // TX stops in the middle of a block and starts another one, with the same settings or others
    for (const CoderSettings& second : {with(16, FecType::Ldpc12), with(64, FecType::Ldpc12)}) {
        for (double seconds : {1.0, 2.0, 3.0, 3.8}) {
            Sound cut = make_sound(with(16, FecType::Ldpc12));
            cut.resize(static_cast<std::size_t>(seconds * SOUND_RATE));
            const Sound rest = make_sound(second);
            cut.insert(cut.end(), rest.begin(), rest.end());
            cut = add_noise(cut, 25);

            // Every packet after the cut is received
            OfdmReceiver receiver(ofdm);
            std::vector<int> count(PACKETS);
            for (std::size_t i = 0; i + 800 <= cut.size(); i += 800) {
                for (const ReceivedPacket& packet : receiver.process({cut.begin() + static_cast<std::ptrdiff_t>(i), cut.begin() + static_cast<std::ptrdiff_t>(i + 800)})) {
                    if (static_cast<double>(i) > (seconds + ofdm.block_time()) * SOUND_RATE && packet.intact) count[packet.header.frame_index]++;
                }
            }
            CHECK(std::count(count.begin(), count.end(), 1) == PACKETS);
        }
    }

    // The values are shown during the block, only the data after the first one
    OfdmReceiver live(ofdm);
    std::size_t shown = 0;
    std::size_t before_packets = 0;
    std::size_t live_packets = 0;
    const Sound long_sound = make_sound(with(16, FecType::Ldpc12));
    for (std::size_t i = 0; i + 800 <= long_sound.size(); i += 800) {
        live_packets += live.process({long_sound.begin() + static_cast<std::ptrdiff_t>(i), long_sound.begin() + static_cast<std::ptrdiff_t>(i + 800)}).size();
        shown += live.get_live_values().size();
        if (live_packets == 0) before_packets = shown;
    }
    CHECK(live_packets == PACKETS && before_packets > 0 && shown > before_packets);

    // How long the packets waiting for a full block will last
    Transmitter waiting(Waveform::Ofdm, ofdm);
    CHECK(waiting.waiting_time() == 0);
    CHECK(waiting.send({with(16, FecType::Ldpc12), 256, 192}, data[0]).empty());
    CHECK(waiting.waiting_time() > 0 && waiting.waiting_time() < ofdm.block_time());
    waiting.finish();
    CHECK(waiting.waiting_time() == 0);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
