#include "ofdm/ofdm_receiver.hpp"

#include "signal/fft.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

static const std::size_t DECIMATION = OfdmPlan::DECIMATION;

/**
 * The echoes that matter are shorter than the prefix, so neighbour carriers are alike. This
 * matrix mixes them to remove most of the noise, without changing what such echoes can do
 * (Wiener filter). It is made for groups of carriers, and is the same for all the groups.
 */
static std::vector<OfdmPlan::Samples> make_smoothing(const OfdmPlan& plan) {
    using Complex = std::complex<double>;
    const double noise = 0.003;
    const std::size_t size = std::min<std::size_t>(plan.settings.carriers, 65);
    std::vector<std::vector<Complex>> matrix(size, std::vector<Complex>(2 * size));

    // Left: likeness + noise. Right: likeness
    for (std::size_t row = 0; row < size; row++) {
        for (std::size_t col = 0; col < size; col++) {
            const double distance = static_cast<double>(row) - static_cast<double>(col);
            const double x = std::numbers::pi * distance * static_cast<double>(plan.prefix) / static_cast<double>(plan.settings.fft_size);
            const Complex likeness = row == col ? 1 : std::sin(x) / x * std::polar(1.0, -x);
            matrix[row][col] = likeness + (row == col ? noise : 0);
            matrix[row][size + col] = likeness;
        }
    }

    // Gauss-Jordan elimination. The diagonal is never zero with this kind of matrix
    for (std::size_t i = 0; i < size; i++) {
        const Complex pivot = matrix[i][i];
        for (Complex& value : matrix[i]) value /= pivot;
        for (std::size_t row = 0; row < size; row++) {
            if (row == i) continue;
            const Complex factor = matrix[row][i];
            for (std::size_t col = i; col < 2 * size; col++) matrix[row][col] -= factor * matrix[i][col];
        }
    }

    std::vector<OfdmPlan::Samples> smoothing(size, OfdmPlan::Samples(size));
    for (std::size_t row = 0; row < size; row++) {
        for (std::size_t col = 0; col < size; col++) smoothing[row][col] = std::complex<float>(matrix[row][size + col]);
    }
    return smoothing;
}

OfdmReceiver::OfdmReceiver(const OfdmSettings& settings) : plan(settings), expected(settings.fft_size), smoothing(make_smoothing(plan)) {
    for (std::size_t i = 0; i < settings.carriers; i++) expected[plan.bin(i)] = plan.training[i];
    inverse_fft(expected);

    float energy = 0;
    for (auto value : expected) energy += std::norm(value);
    for (auto& value : expected) value = std::conj(value) / std::sqrt(energy);
}

// Shift the sound down to 0 Hz, and keep one sample out of DECIMATION
void OfdmReceiver::filter_sound(const std::vector<float>& sound) {
    for (float value : sound) {
        unfiltered.push_back(value * std::complex<float>(std::polar(1.0, -2 * std::numbers::pi * phase)));
        phase = std::fmod(phase + plan.settings.center / OfdmPlan::SOUND_RATE, 1.0);
    }

    const std::vector<float>& filter = plan.rate_filter;
    std::size_t used = 0;
    for (; used + filter.size() <= unfiltered.size(); used += DECIMATION) {
        std::complex<float> sum = 0;
        for (std::size_t i = 0; i < filter.size(); i++) sum += unfiltered[used + i] * filter[i];
        samples.push_back(sum);
    }
    unfiltered.erase(unfiltered.begin(), unfiltered.begin() + static_cast<std::ptrdiff_t>(used));
}

// --- Training ---

// Compare the samples at this position with the two trainings
float OfdmReceiver::path_level(std::size_t position) const {
    const std::size_t size = expected.size();
    float level = 0;
    for (std::size_t copy = 0; copy < 2; copy++) {
        std::complex<float> sum = 0;
        for (std::size_t i = 0; i < size; i++) sum += samples[position + copy * size + i] * expected[i];
        level += std::norm(sum);
    }
    return level;
}

/**
 * With many echoes, no path is strong alone. But each one is received twice, so the two parts
 * of the sound are still identical. A constant tone also is: that is why both are needed.
 */
bool OfdmReceiver::is_training(std::size_t position) const {
    const std::size_t size = expected.size();
    std::complex<float> product = 0;
    float first = 0;
    float second = 0;
    for (std::size_t i = 0; i < size; i++) {
        const std::complex<float> a = samples[position + i];
        const std::complex<float> b = samples[position + size + i];
        product += b * std::conj(a);
        first += std::norm(a);
        second += std::norm(b);
    }

    const float energy = first + second;
    if (energy < 1e-9f) return false; // silence

    // From 0 to 1. Noise and data stay below 0.1
    const float path = path_level(position) / energy;
    const float same = std::norm(product) / std::max(first * second, 1e-18f);
    return path > 0.18f || (path > 0.05f && same > 0.3f);
}

// Best start for a training found near this position
std::size_t OfdmReceiver::find_start(std::size_t position) const {
    // After a silence, the first match can be with the prefix only, long before the real start
    std::vector<float> paths;
    for (std::size_t i = 0; i < plan.training_size + plan.prefix; i++) paths.push_back(path_level(position + i));
    const auto strongest = std::max_element(paths.begin(), paths.begin() + static_cast<std::ptrdiff_t>(plan.training_size));
    const std::size_t peak = static_cast<std::size_t>(strongest - paths.begin());

    // The strongest path is not always the first one. Choose the start that keeps the most energy in the prefix.
    // The filters spread each path, so leave some room before it
    const std::size_t early = 7;
    const std::size_t length = plan.prefix - early - OfdmPlan::EDGE;
    std::size_t best = peak;
    float best_energy = 0;
    for (std::size_t start = peak - std::min(peak, length - 1); start <= peak; start++) {
        float energy = 0;
        for (std::size_t i = 0; i < length; i++) energy += paths[start + i];
        if (energy > best_energy * 1.0001f) {
            best_energy = energy;
            best = start;
        }
    }

    // Many starts are as good with a single path: stay close to it
    if (paths[peak] > 0.9f * best_energy) best = peak;
    return std::max(position + best, early) - early;
}

bool OfdmReceiver::find_training() {
    while (next + plan.training_size + plan.prefix + 2 * expected.size() < samples.size()) {
        if (is_training(next)) {
            read_training(find_start(next));
            return true;
        }
        next++;
    }
    return false;
}

void OfdmReceiver::read_training(std::size_t start) {
    const std::size_t carriers = plan.settings.carriers;
    const std::size_t size = expected.size();

    // The two copies are identical: what turned between them is the frequency error
    std::complex<float> sum = 0;
    for (std::size_t i = 0; i < size; i++) sum += samples[start + size + i] * std::conj(samples[start + i]);
    turn = std::arg(sum) / static_cast<double>(size);

    const Samples first = read_carriers(start);
    const Samples second = read_carriers(start + size);
    Samples measured(carriers);
    for (std::size_t i = 0; i < carriers; i++) measured[i] = (first[i] + second[i]) / (2.0f * plan.training[i]);

    channel.assign(carriers, 0);
    float average = 0;
    for (std::size_t row = 0; row < carriers; row++) {
        // Group with this carrier in the middle, except at both ends
        const std::size_t group = smoothing.size();
        const std::size_t begin = std::min(row - std::min(row, group / 2), carriers - group);
        for (std::size_t i = 0; i < group; i++) channel[row] += smoothing[row - begin][i] * measured[begin + i];
        average += std::norm(channel[row]) / static_cast<float>(carriers);
    }

    // What is different between the copies is noise. Average it with the neighbours
    trust.resize(carriers);
    levels.resize(carriers);
    noise_levels.resize(carriers);
    for (std::size_t i = 0; i < carriers; i++) {
        const std::size_t from = i < 6 ? 0 : i - 6;
        const std::size_t to = std::min(i + 7, carriers);
        float noise = 0;
        for (std::size_t k = from; k < to; k++) noise += std::norm(second[k] - first[k]) / (2 * static_cast<float>(to - from));

        const float power = std::norm(channel[i]);
        trust[i] = power / (noise + 0.003f * average + 1e-12f);
        levels[i] = 10 * std::log10(power + 1e-12f);
        noise_levels[i] = 10 * std::log10(noise + 1e-12f);
    }

    training_count++;
    following = true;
    symbol = 0;
    angle = angle_speed = slope = slope_speed = 0;
    next = start + 2 * size + plan.prefix;
    values.clear();
    weights.clear();
    values_start = next;
    header.reset();
}

OfdmPlan::Samples OfdmReceiver::read_carriers(std::size_t position) const {
    Samples data(expected.size());
    for (std::size_t i = 0; i < data.size(); i++) {
        data[i] = samples[position + i] * std::complex<float>(std::polar(1.0, -turn * static_cast<double>(position + i)));
    }
    fft(data);

    Samples carriers(plan.settings.carriers);
    for (std::size_t i = 0; i < plan.settings.carriers; i++) carriers[i] = data[plan.bin(i)];
    return carriers;
}

// --- Data ---

void OfdmReceiver::read_symbol() {
    Samples carriers = read_carriers(next);
    auto place = [&](std::size_t carrier) { return static_cast<float>(carrier) - static_cast<float>(plan.settings.carriers / 2); };

    // Remove the channel
    for (std::size_t i = 0; i < carriers.size(); i++) {
        carriers[i] *= std::conj(channel[i]) / std::max(std::norm(channel[i]), 1e-12f) * std::polar(1.0f, -angle - slope * place(i));
    }

    // The two sound cards never have exactly the same speed: all the carriers turn slowly, and
    // the high ones more than the low ones. The pilots show it
    std::complex<float> sum = 0;
    for (std::size_t i = 0; i < plan.settings.carriers; i++) {
        if (plan.is_pilot[i]) sum += carriers[i] * plan.random_sign(symbol, i) * trust[i];
    }
    const float angle_error = std::arg(sum);
    float slope_error = 0;
    float total = 1e-12f;
    for (std::size_t i = 0; i < plan.settings.carriers; i++) {
        if (!plan.is_pilot[i]) continue;
        const std::complex<float> left = carriers[i] * plan.random_sign(symbol, i) * std::polar(1.0f, -angle_error);
        slope_error += trust[i] * place(i) * left.imag();
        total += trust[i] * place(i) * place(i) * OfdmPlan::PILOT_LEVEL;
    }
    slope_error /= total;

    for (std::size_t carrier : plan.data_carriers) {
        values.push_back(carriers[carrier] * std::polar(1.0f, -0.5f * (angle_error + slope_error * place(carrier))));
        weights.push_back(trust[carrier]);
    }

    angle_speed += 0.1f * angle_error;
    angle += 0.5f * angle_error + angle_speed;
    slope_speed += 0.05f * slope_error;
    slope += 0.3f * slope_error + slope_speed;
    symbol++;
    next += plan.symbol;
}

/**
 * Try with the first copy alone, then with more and more copies together.
 * @return false if more values are needed. When all the copies are damaged, header stays empty.
 */
bool OfdmReceiver::read_header_copies() {
    IQ symbols(HEADER_SYMBOLS);
    std::vector<float> sure(HEADER_SYMBOLS);
    std::vector<std::complex<float>> sums(HEADER_SYMBOLS);

    for (std::size_t copy = 0; copy < MAX_HEADER_COPIES; copy++) {
        const std::size_t first = copy * HEADER_SYMBOLS;
        if (values.size() < first + HEADER_SYMBOLS) return false;
        for (std::size_t i = 0; i < HEADER_SYMBOLS; i++) {
            sums[i] += weights[first + i] * values[first + i];
            sure[i] += weights[first + i];
            symbols.set_iq(i, sums[i] / std::max(sure[i], 1e-12f));
        }
        header = decode_header(symbols, sure);
        if (header) return true;
    }
    return true;
}

void OfdmReceiver::decode_packets(std::vector<ReceivedPacket>& packets) {
    // First values, removed from the ones waiting
    auto take = [&](std::size_t count, IQ& symbols, std::vector<float>& sure) {
        const auto size = static_cast<std::ptrdiff_t>(count);
        symbols = IQ(std::vector<std::complex<float>>(values.begin(), values.begin() + size));
        sure.assign(weights.begin(), weights.begin() + size);
        values.erase(values.begin(), values.begin() + size);
        weights.erase(weights.begin(), weights.begin() + size);
    };
    IQ symbols;
    std::vector<float> sure;

    while (following) {
        if (!header) {
            if (!read_header_copies()) return;
            values_start = next - (values.size() + plan.data_carriers.size() - 1) / plan.data_carriers.size() * plan.symbol;

            // End of the packets, or damaged: look for another training from here
            if (!header) {
                following = false;
                next = values_start - plan.prefix;
                return;
            }
        }

        const std::size_t count = FrameCoder(header->settings).count_symbols(PACKET_DATA_SIZE);
        const std::size_t headers = header_copies(count) * HEADER_SYMBOLS;
        if (values.size() < headers + count) return;
        take(headers, symbols, sure);
        take(count, symbols, sure);
        packets.push_back(decode_packet(*header, symbols, sure));
        header.reset();
    }
}

std::vector<ReceivedPacket> OfdmReceiver::process(const std::vector<float>& sound) {
    filter_sound(sound);
    std::vector<ReceivedPacket> packets;

    while (true) {
        if (!following && !find_training()) break;
        if (next + expected.size() > samples.size()) break;
        read_symbol();
        decode_packets(packets);
    }

    // Forget the samples already used. After a damaged header, the search goes back to its first OFDM symbol
    const std::size_t kept = (MAX_HEADER_COPIES * HEADER_SYMBOLS / plan.data_carriers.size() + 4) * plan.symbol;
    if (next > kept) {
        const std::size_t used = next - kept;
        samples.erase(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(std::min(used, samples.size())));
        next -= used;
        // The frequency correction depends on the position
        angle += static_cast<float>(std::remainder(turn * static_cast<double>(used), 2 * std::numbers::pi));
    }
    return packets;
}
