#include "ofdm/ofdm_transmitter.hpp"

#include "link/packet.hpp"
#include "signal/fft.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

static const std::size_t DECIMATION = OfdmPlan::DECIMATION;
static const std::size_t EDGE = OfdmPlan::EDGE;

// OFDM has rare but high peaks. This level leaves room for them, the few higher ones are cut
static const float LEVEL = 0.22f;
static const float MAX_SOUND = 0.9f;

OfdmTransmitter::OfdmTransmitter(const OfdmSettings& settings) : plan(settings) {}

OfdmPlan::Samples OfdmTransmitter::to_samples(const Samples& carriers) const {
    Samples data(plan.settings.fft_size);
    for (std::size_t i = 0; i < plan.settings.carriers; i++) data[plan.bin(i)] = carriers[i];
    inverse_fft(data);

    // Average power of 1 for carriers with a power of 1
    for (auto& value : data) value *= static_cast<float>(data.size()) / std::sqrt(static_cast<float>(plan.settings.carriers));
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
    symbols = 0;
    started = true;
}

void OfdmTransmitter::add_symbol() {
    Samples carriers(plan.settings.carriers);
    for (std::size_t i = 0; i < plan.settings.carriers; i++) {
        if (plan.is_pilot[i]) carriers[i] = OfdmPlan::PILOT_LEVEL * plan.random_sign(symbols, i);
    }
    for (std::size_t i = 0; i < plan.data_carriers.size(); i++) carriers[plan.data_carriers[i]] = waiting[i];
    waiting.erase(waiting.begin(), waiting.begin() + static_cast<std::ptrdiff_t>(plan.data_carriers.size()));

    add_samples(to_samples(carriers), plan.prefix);
    symbols++;
}

// Complete the last OFDM symbol with values that mean nothing
void OfdmTransmitter::fill_symbol() {
    if (waiting.empty()) return;
    while (waiting.size() < plan.data_carriers.size()) waiting.push_back(plan.random_sign(symbols, plan.data_carriers[waiting.size()]));
    add_symbol();
}

std::vector<float> OfdmTransmitter::send(const IQ& packet) {
    if (!started || symbols >= plan.symbols_per_training) {
        fill_symbol();
        add_training();
    }

    for (std::size_t copy = 1; copy < header_copies(packet.getsize() - HEADER_SYMBOLS); copy++) {
        for (std::size_t i = 0; i < HEADER_SYMBOLS; i++) waiting.push_back(packet.get_iq(i));
    }
    for (std::size_t i = 0; i < packet.getsize(); i++) waiting.push_back(packet.get_iq(i));
    while (waiting.size() >= plan.data_carriers.size()) add_symbol();
    return take_sound();
}

std::vector<float> OfdmTransmitter::finish() {
    if (!started) return {};
    fill_symbol();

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
            const float value = LEVEL * std::numbers::sqrt2_v<float> * static_cast<float>(DECIMATION) * (sum * carrier).real();
            sound.push_back(std::clamp(value, -MAX_SOUND, MAX_SOUND));
        }
    }

    history.erase(history.begin(), history.end() - static_cast<std::ptrdiff_t>(past));
    return sound;
}
