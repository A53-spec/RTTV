#include "ofdm/ofdm_receiver.hpp"

#include "signal/fft.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

static const std::size_t DECIMATION = OfdmPlan::DECIMATION;

// Values between two samples: each one uses the 16 samples around it
static const std::size_t TAPS = 16;
static const std::size_t STEPS = 512; // positions between two samples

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

static std::vector<float> make_interpolation() {
    std::vector<float> filter;
    for (std::size_t step = 0; step <= STEPS; step++) {
        for (std::size_t tap = 0; tap < TAPS; tap++) {
            const double x = static_cast<double>(tap) - (TAPS / 2 - 1) - static_cast<double>(step) / STEPS;
            const double sinc = std::abs(x) < 1e-9 ? 1 : std::sin(std::numbers::pi * x) / (std::numbers::pi * x);
            const double place = x / (TAPS / 2);
            const double window = std::cyl_bessel_i(0, 6 * std::sqrt(std::max(1 - place * place, 0.0))) / std::cyl_bessel_i(0, 6);
            filter.push_back(static_cast<float>(sinc * window));
        }
    }
    return filter;
}

OfdmReceiver::OfdmReceiver(const OfdmSettings& settings)
    : plan(settings), expected(settings.fft_size), smoothing(make_smoothing(plan)), interpolation(make_interpolation()),
      is_data(plan.block_order.size(), true) {
    for (std::size_t i = 0; i < settings.carriers; i++) expected[plan.bin(i)] = plan.training[i];
    inverse_fft(expected);

    float energy = 0;
    for (auto value : expected) energy += std::norm(value);
    for (auto& value : expected) value /= std::sqrt(energy);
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

/**
 * Compare the samples at each position with the two trainings: energy received by a path that
 * starts there. With an FFT, all the positions are compared at once.
 */
std::vector<float> OfdmReceiver::path_levels(std::size_t position, std::size_t count) const {
    const std::size_t size = expected.size();
    const std::size_t used = count + 2 * size;
    const std::size_t fft_size = std::bit_ceil(used);

    const auto first = samples.begin() + static_cast<std::ptrdiff_t>(position);
    Samples sound(first, first + static_cast<std::ptrdiff_t>(used));
    Samples training = expected;
    sound.resize(fft_size);
    training.resize(fft_size);
    fft(sound);
    fft(training);
    for (std::size_t i = 0; i < fft_size; i++) sound[i] *= std::conj(training[i]);
    inverse_fft(sound);

    std::vector<float> levels_found;
    for (std::size_t i = 0; i < count; i++) levels_found.push_back(std::norm(sound[i]) + std::norm(sound[i + size]));
    return levels_found;
}

/**
 * With many echoes, no path is strong alone. But each one is received twice, so the two parts
 * of the sound are still identical. A constant tone also is: that is why both are needed.
 */
bool OfdmReceiver::find_training() {
    const std::size_t size = expected.size();
    const std::size_t margin = plan.training_size + plan.prefix + 2 * size + TAPS; // for read_training()

    while (next + margin + size / 4 < samples.size()) {
        const std::size_t count = std::min(samples.size() - margin - next, 4 * size);
        const std::vector<float> paths = path_levels(next, count);

        // Energy of both parts and their likeness, updated from one position to the next
        std::complex<double> product = 0;
        double first = 0;
        double second = 0;
        auto add = [&](std::size_t place, double sign) {
            const std::complex<double> a = samples[place];
            const std::complex<double> b = samples[place + size];
            product += sign * b * std::conj(a);
            first += sign * std::norm(a);
            second += sign * std::norm(b);
        };
        for (std::size_t i = 0; i < size; i++) add(next + i, 1);

        for (std::size_t i = 0; i < count; i++) {
            // From 0 to 1. Noise and data stay below 0.1
            const double energy = first + second;
            const double path = paths[i] / std::max(energy, 1e-18);
            const double same = std::norm(product) / std::max(first * second, 1e-18);
            if (energy > 1e-9 && (path > 0.18 || (path > 0.05 && same > 0.3))) {
                read_training(find_start(next + i));
                return true;
            }
            add(next + i, -1);
            add(next + i + size, 1);
        }
        next += count;
    }
    return false;
}

// Best start for a training found near this position
std::size_t OfdmReceiver::find_start(std::size_t position) const {
    // After a silence, the first match can be with the prefix only, long before the real start
    const std::vector<float> paths = path_levels(position, plan.training_size + plan.prefix);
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

/**
 * The two sound cards never have exactly the same speed. Between the two copies of the training,
 * the high carriers turned more than the low ones: this gives the difference.
 */
double OfdmReceiver::measure_speed(const Samples& first, const Samples& second) const {
    const std::size_t half = first.size() / 2;
    std::complex<float> sum = 0;
    float noise = 0;
    float total = 1e-12f;
    for (std::size_t i = 0; i < first.size(); i++) {
        noise += std::norm(second[i] - first[i]);
        total += std::norm(first[i]);
        if (i + half < first.size()) sum += second[i + half] * std::conj(first[i + half]) * std::conj(second[i] * std::conj(first[i]));
    }
    const double error = -std::arg(sum) / static_cast<double>(half) / (2 * std::numbers::pi);

    // Few carriers and a short training are not precise: then, trust it less than a usual difference
    const double count = static_cast<double>(first.size());
    const double doubt = std::sqrt(2 * noise / total / count) / static_cast<double>(half) / (2 * std::numbers::pi);
    const double usual = 0.0001;
    return error * usual * usual / (usual * usual + doubt * doubt);
}

void OfdmReceiver::read_training(std::size_t start) {
    const std::size_t carriers = plan.settings.carriers;
    const std::size_t size = expected.size();
    block_start = static_cast<double>(start);

    // The two copies are identical: what turned between them is the frequency error
    std::complex<float> sum = 0;
    for (std::size_t i = 0; i < size; i++) sum += samples[start + size + i] * std::conj(samples[start + i]);
    turn = std::arg(sum) / static_cast<double>(size);

    speed = 0;
    speed = measure_speed(read_carriers(0), read_carriers(size));
    const Samples first = read_carriers(0);
    const Samples second = read_carriers(size);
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
    angle = angle_speed = slope = slope_speed = 0;
    values.clear();
    weights.clear();
    errors.clear();
    first_unreadable = 0;
}

// position: samples since the start of the training, for TX
OfdmPlan::Samples OfdmReceiver::read_carriers(std::size_t position) const {
    Samples data(expected.size());
    for (std::size_t i = 0; i < data.size(); i++) {
        const double time = static_cast<double>(position + i) * (1 + speed);
        const double place = block_start + time;
        const std::size_t before = static_cast<std::size_t>(place);
        const float* filter = &interpolation[static_cast<std::size_t>((place - static_cast<double>(before)) * STEPS + 0.5) * TAPS];

        std::complex<float> sum = 0;
        for (std::size_t tap = 0; tap < TAPS; tap++) {
            // Zero before the first sample
            if (before + tap + 1 >= TAPS / 2) sum += samples[before + tap + 1 - TAPS / 2] * filter[tap];
        }
        data[i] = sum * std::complex<float>(std::polar(1.0, -turn * time));
    }
    fft(data);

    Samples carriers(plan.settings.carriers);
    for (std::size_t i = 0; i < plan.settings.carriers; i++) carriers[i] = data[plan.bin(i)];
    return carriers;
}

// --- Data ---

void OfdmReceiver::read_symbol(std::size_t symbol) {
    Samples carriers = read_carriers(2 * expected.size() + plan.prefix + symbol * plan.symbol);
    auto place = [&](std::size_t carrier) { return static_cast<float>(carrier) - static_cast<float>(plan.settings.carriers / 2); };

    // Remove the channel
    for (std::size_t i = 0; i < carriers.size(); i++) {
        carriers[i] *= std::conj(channel[i]) / std::max(std::norm(channel[i]), 1e-12f) * std::polar(1.0f, -angle - slope * place(i));
    }

    // The frequency and the speed are never known exactly: all the carriers turn slowly, and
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

    // What is still wrong on the pilots is noise. 1: as much as during the training
    float error = 0;
    float total_trust = 0;
    for (std::size_t i = 0; i < plan.settings.carriers; i++) {
        if (!plan.is_pilot[i]) continue;
        const std::complex<float> value = carriers[i] * plan.random_sign(symbol, i) * std::polar(1.0f, -angle_error - slope_error * place(i));
        error += trust[i] * std::norm(value - OfdmPlan::PILOT_LEVEL) / static_cast<float>(plan.settings.pilots);
        total_trust += trust[i] / static_cast<float>(plan.settings.pilots);
    }
    if (error < total_trust && first_unreadable == errors.size()) first_unreadable++;
    errors.push_back(error);

    for (std::size_t carrier : plan.data_carriers) {
        values.push_back(carriers[carrier] * std::polar(1.0f, -0.5f * (angle_error + slope_error * place(carrier))));
        weights.push_back(trust[carrier]);
        if (is_data[values.size() - 1]) live_values.push_back(values.back());
    }

    angle_speed += 0.1f * angle_error;
    angle += 0.5f * angle_error + angle_speed;
    slope_speed += 0.05f * slope_error;
    slope += 0.3f * slope_error + slope_speed;
}

// Put the values of the block in the order of the packets
void OfdmReceiver::reorder_block() {
    // Trust the OFDM symbols with a sudden noise less. With few pilots, stay close to the average
    const std::size_t count = plan.data_carriers.size();
    const float pilots = static_cast<float>(plan.settings.pilots);
    float average = 0.01f;
    for (float error : errors) average += error / static_cast<float>(errors.size());

    std::vector<std::complex<float>> ordered;
    std::vector<float> ordered_weights;
    for (std::size_t place : plan.block_order) {
        ordered.push_back(values[place]);
        ordered_weights.push_back(weights[place] * (pilots + 4) / (pilots * errors[place / count] + 4 * average));
    }
    values = std::move(ordered);
    weights = std::move(ordered_weights);
}

// Header at this place in the block. Try with the first copy alone, then with more and more copies together
std::optional<PacketHeader> OfdmReceiver::read_header_copies(std::size_t start) const {
    IQ symbols(HEADER_SYMBOLS);
    std::vector<float> sure(HEADER_SYMBOLS);
    std::vector<std::complex<float>> sums(HEADER_SYMBOLS);

    for (std::size_t copy = 0; copy < MAX_HEADER_COPIES; copy++) {
        const std::size_t first = start + copy * HEADER_SYMBOLS;
        if (first + HEADER_SYMBOLS > values.size()) break;
        for (std::size_t i = 0; i < HEADER_SYMBOLS; i++) {
            sums[i] += weights[first + i] * values[first + i];
            sure[i] += weights[first + i];
            symbols.set_iq(i, sums[i] / std::max(sure[i], 1e-12f));
        }
        if (const auto header = decode_header(symbols, sure)) return header;
    }
    return {};
}

std::vector<ReceivedPacket> OfdmReceiver::decode_block() {
    std::vector<ReceivedPacket> packets;
    std::size_t last_size = 0;

    for (std::size_t start = 0; start < values.size();) {
        const auto header = read_header_copies(start);
        if (!header) {
            // End of the packets, or damaged: the next one is probably as long as the last one
            if (last_size == 0) break;
            start += last_size;
            continue;
        }

        const std::size_t count = FrameCoder(header->settings).count_symbols(PACKET_DATA_SIZE);
        const std::size_t data = start + header_copies(count) * HEADER_SYMBOLS;
        if (data + count > values.size()) break;
        if (packets.empty()) is_data.assign(values.size(), false);
        for (std::size_t i = data; i < data + count; i++) is_data[plan.block_order[i]] = true;
        const auto first = static_cast<std::ptrdiff_t>(data);
        const auto last = static_cast<std::ptrdiff_t>(data + count);
        packets.push_back(decode_packet(*header, IQ(std::vector<std::complex<float>>(values.begin() + first, values.begin() + last)),
                                        std::vector<float>(weights.begin() + first, weights.begin() + last)));
        last_size = data + count - start;
        start += last_size;
    }
    return packets;
}

std::vector<ReceivedPacket> OfdmReceiver::process(const std::vector<float>& sound) {
    filter_sound(sound);
    live_values.clear();
    std::vector<ReceivedPacket> packets;

    while (following || find_training()) {
        // Keep some room: the next samples are needed between the last ones
        while (errors.size() < plan.block_symbols && next_symbol_end() + TAPS < samples.size()) read_symbol(errors.size());
        if (errors.size() < plan.block_symbols) break;

        reorder_block();
        const std::vector<ReceivedPacket> found = decode_block();
        packets.insert(packets.end(), found.begin(), found.end());
        following = false;

        // Nothing: it was perhaps not a training. Search again just after it
        damaged_count += found.empty();
        const std::size_t end = next_symbol_end() - plan.symbol;
        next = found.empty() ? static_cast<std::size_t>(block_start) + expected.size() : end;

        // TX was perhaps stopped, and started another block in the middle of this one
        if (!found.empty() && first_unreadable < errors.size()) next = end - (errors.size() - first_unreadable + 1) * plan.symbol;
    }

    // Forget the samples already used
    const std::size_t oldest = following ? static_cast<std::size_t>(block_start) : next;
    const std::size_t used = std::min(oldest - std::min(oldest, plan.symbol), samples.size());
    samples.erase(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(used));
    next -= std::min(next, used);
    block_start -= static_cast<double>(used);
    return packets;
}

// Position after the last sample of the next OFDM symbol
std::size_t OfdmReceiver::next_symbol_end() const {
    const double length = static_cast<double>(2 * expected.size() + (errors.size() + 1) * plan.symbol);
    return static_cast<std::size_t>(block_start + length * (1 + speed)) + 1;
}
