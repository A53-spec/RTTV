#include "ofdm/ofdm_transmitter.hpp"

#include "signal/fft.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

static const std::size_t DECIMATION = OfdmPlan::DECIMATION;
static const std::size_t EDGE = OfdmPlan::EDGE;

static const float MAX_SOUND = 0.9f; // higher peaks are cut

// OFDM has rare but high peaks. The lower they are, the louder everything else can be. They are
// lowered by moving the values a little: much less is possible when the points are close
static float get_level(unsigned int qam_order) {
    if (qam_order <= 4) return 0.33f;
    if (qam_order <= 16) return 0.29f;
    if (qam_order <= 64) return 0.25f;
    return qam_order <= 256 ? 0.22f : 0.21f;
}

// Longest move of a value, compared to half the distance between two points
static const float MAX_MOVE = 0.35f;

std::size_t packets_per_block(const CoderSettings& settings, const OfdmSettings& ofdm) {
    const std::size_t room = ofdm.block_symbols() * (ofdm.carriers - ofdm.pilots) - HEADER_COPIES * HEADER_SYMBOLS;

    // A group of 4 packets is never longer than 4 packets alone, so start from this
    std::size_t packets = std::clamp<std::size_t>(room / count_symbols(settings, 1), 1, MAX_PACKETS);
    while (packets < MAX_PACKETS && count_symbols(settings, packets + 1) <= room) packets++;
    return packets;
}

OfdmTransmitter::OfdmTransmitter(const OfdmSettings& settings) : plan(settings) {}

OfdmPlan::Samples OfdmTransmitter::to_samples(const Samples& carriers) const {
    Samples data(plan.settings.fft_size);
    for (std::size_t i = 0; i < plan.settings.carriers; i++) data[plan.bin(i)] = carriers[i];
    inverse_fft(data);

    // Same average power for any number of carriers
    const float level = get_level(header.settings.qam_order);
    for (auto& value : data) value *= level * static_cast<float>(data.size()) / std::sqrt(static_cast<float>(plan.settings.carriers));
    return data;
}

// Add a periodic signal: the prefix is its end, and it continues for EDGE samples under the next symbol
void OfdmTransmitter::add_samples(const Samples& body, std::size_t prefix) {
    const std::size_t start = samples.size() < EDGE ? 0 : samples.size() - EDGE;
    const std::size_t count = prefix + body.size();
    samples.resize(start + count + EDGE);

    for (std::size_t i = 0; i < count + EDGE; i++) {
        float gain = 1;
        const auto edge = [](std::size_t position) {
            return 0.5f - 0.5f * std::cos(std::numbers::pi_v<float> * (static_cast<float>(position) + 0.5f) / static_cast<float>(EDGE));
        };
        if (i < EDGE) gain = edge(i);
        if (i >= count) gain = 1 - edge(i - count);
        samples[start + i] += gain * body[(i + body.size() - prefix) % body.size()];
    }
}

void OfdmTransmitter::add_training() {
    const Samples once = to_samples(plan.training);
    Samples twice = once;
    twice.insert(twice.end(), once.begin(), once.end());
    add_samples(twice, plan.prefix);
}

/**
 * Compute the sound between the samples too, cut its peaks, and look at what this changes on
 * each carrier. Keep only a small part of it, then do it again: the sum of many small
 * moves is enough to remove a peak. RX has nothing to do.
 */
void OfdmTransmitter::lower_peaks(Samples& carriers) const {
    const float limit = 0.95f * MAX_SOUND / (get_level(header.settings.qam_order) * std::numbers::sqrt2_v<float>);
    const float max_move = MAX_MOVE * std::sqrt(1.5f / static_cast<float>(header.settings.qam_order - 1));
    const std::size_t count = plan.settings.carriers;
    const std::size_t size = 2 * plan.settings.fft_size;
    const float scale = static_cast<float>(size) / std::sqrt(static_cast<float>(count));
    auto bin = [&](std::size_t carrier) { return (carrier + size - count / 2) % size; };

    const Samples original = carriers;
    Samples moves(count);
    for (int pass = 0; pass < 12; pass++) {
        Samples samples_between(size);
        for (std::size_t i = 0; i < count; i++) samples_between[bin(i)] = carriers[i] * scale;
        inverse_fft(samples_between);

        // Keep only what is above the limit
        bool too_high = false;
        for (auto& value : samples_between) {
            const float height = std::abs(value);
            too_high |= height > limit;
            value = height > limit ? value * (1 - limit / height) : 0;
        }
        if (!too_high) return;

        fft(samples_between);
        for (std::size_t i = 0; i < count; i++) {
            if (plan.is_pilot[i]) continue;
            moves[i] -= 2.0f / scale * samples_between[bin(i)];
            const float length = std::abs(moves[i]);
            if (length > max_move) moves[i] *= max_move / length;
            carriers[i] = original[i] + moves[i];
        }
    }
}

void OfdmTransmitter::add_block() {
    add_training();
    const std::size_t count = plan.data_carriers.size();

    // One header for all the packets
    header.packets = static_cast<uint8_t>(waiting.size());
    const IQ header_symbols = make_header_symbols(header);
    std::vector<std::complex<float>> values;
    auto add = [&](const IQ& part) {
        for (std::size_t i = 0; i < part.getsize(); i++) values.push_back(part.get_iq(i));
    };
    for (std::size_t copy = 0; copy < HEADER_COPIES; copy++) add(header_symbols);

    auto packet = waiting.begin();
    for (std::size_t group : make_groups(header.settings, waiting.size())) {
        const auto end = packet + static_cast<std::ptrdiff_t>(group);
        add(make_symbols(header.settings, Frames(packet, end)));
        packet = end;
    }
    waiting.clear();

    // Complete the block with values that mean nothing
    for (std::size_t i = values.size(); i < plan.block_order.size(); i++) values.push_back(plan.random_sign(i / count, i % count));

    std::vector<Samples> symbols(plan.block_symbols, Samples(plan.settings.carriers));
    for (std::size_t i = 0; i < values.size(); i++) {
        const std::size_t place = plan.block_order[i];
        symbols[place / count][plan.data_carriers[place % count]] = values[i];
    }

    for (std::size_t symbol = 0; symbol < symbols.size(); symbol++) {
        for (std::size_t i = 0; i < plan.settings.carriers; i++) {
            if (plan.is_pilot[i]) symbols[symbol][i] = OfdmPlan::PILOT_LEVEL * plan.random_sign(symbol, i);
        }
        lower_peaks(symbols[symbol]);
        add_samples(to_samples(symbols[symbol]), plan.prefix);
    }
}

std::vector<float> OfdmTransmitter::send(const PacketHeader& new_header, const Frame& data) {
    std::vector<float> sound;
    if (!waiting.empty() && new_header != next_header(header, waiting.size())) {
        add_block();
        sound = take_sound();
    }
    if (waiting.empty()) {
        if (new_header.settings != header.settings || capacity == 1) capacity = packets_per_block(new_header.settings, plan.settings);
        header = new_header;
    }
    waiting.push_back(data);

    if (waiting.size() >= capacity) {
        add_block();
        const std::vector<float> block = take_sound();
        sound.insert(sound.end(), block.begin(), block.end());
    }
    return sound;
}

double OfdmTransmitter::waiting_time() const {
    return plan.settings.block_time() * static_cast<double>(waiting.size()) / static_cast<double>(capacity);
}

std::vector<float> OfdmTransmitter::finish() {
    if (waiting.empty() && samples.empty()) return {};
    if (!waiting.empty()) add_block();

    // Silence, to push everything out of the filter
    samples.resize(samples.size() + plan.rate_filter.size() / DECIMATION + 1 + EDGE);
    std::vector<float> sound = take_sound();
    *this = OfdmTransmitter(plan.settings);
    return sound;
}

// Change the finished samples to the rate of the sound, around the center frequency
std::vector<float> OfdmTransmitter::take_sound() {
    const std::vector<float>& filter = plan.rate_filter;
    const std::size_t past = (filter.size() - 1) / DECIMATION; // samples needed before each one
    if (history.empty()) history.resize(past);

    const auto end = samples.end() - static_cast<std::ptrdiff_t>(EDGE);
    history.insert(history.end(), samples.begin(), end);
    samples.erase(samples.begin(), end);

    std::vector<float> sound;
    for (std::size_t n = past; n < history.size(); n++) {
        for (std::size_t step = 0; step < DECIMATION; step++) {
            std::complex<float> sum = 0;
            for (std::size_t i = 0; step + i * DECIMATION < filter.size(); i++) sum += history[n - i] * filter[step + i * DECIMATION];

            const std::complex<float> carrier(std::polar(1.0, 2 * std::numbers::pi * phase));
            phase = std::fmod(phase + plan.settings.center / OfdmPlan::SOUND_RATE, 1.0);
            const float value = std::numbers::sqrt2_v<float> * static_cast<float>(DECIMATION) * (sum * carrier).real();
            sound.push_back(std::clamp(value, -MAX_SOUND, MAX_SOUND));
        }
    }

    history.erase(history.begin(), history.end() - static_cast<std::ptrdiff_t>(past));
    return sound;
}
