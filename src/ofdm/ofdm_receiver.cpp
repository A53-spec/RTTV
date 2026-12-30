#include "ofdm/ofdm_receiver.hpp"

#include "signal/fft.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <future>
#include <limits>
#include <numbers>
#include <utility>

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

OfdmPlan::Samples OfdmReceiver::smooth(const Samples& carriers) const {
    const std::size_t group = smoothing.size();
    const std::size_t half = group / 2;
    const std::size_t last = carriers.size() - group + half; // the last carrier in the middle of its group
    Samples result(carriers.size());

    // Both ends: the first group and the last one
    for (std::size_t row = 0; row < carriers.size(); row++) {
        if (row >= half && row <= last) continue;
        const std::size_t begin = row < half ? 0 : carriers.size() - group;
        for (std::size_t i = 0; i < group; i++) result[row] += smoothing[row - begin][i] * carriers[begin + i];
    }

    // All the others use the same line of the matrix. Written with real numbers, the compiler
    // computes several carriers at once
    const float* in = reinterpret_cast<const float*>(carriers.data());
    float* out = reinterpret_cast<float*>(result.data() + half);
    for (std::size_t i = 0; i < group; i++) {
        const float re = smoothing[half][i].real();
        const float im = smoothing[half][i].imag();
        for (std::size_t k = 0; k < 2 * (last - half + 1); k += 2) {
            out[k] += re * in[2 * i + k] - im * in[2 * i + k + 1];
            out[k + 1] += re * in[2 * i + k + 1] + im * in[2 * i + k];
        }
    }
    return result;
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

    channel = smooth(measured);
    float average = 0;
    for (auto value : channel) average += std::norm(value) / static_cast<float>(carriers);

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
    received.clear();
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

    for (std::size_t i = 0; i < carriers.size(); i++) carriers[i] *= std::polar(1.0f, -0.5f * (angle_error + slope_error * place(i)));
    for (std::size_t i = 0; i < plan.data_carriers.size(); i++) {
        if (is_data[symbol * plan.data_carriers.size() + i]) live_values.push_back(carriers[plan.data_carriers[i]]);
    }
    received.push_back(std::move(carriers));

    angle_speed += 0.1f * angle_error;
    angle += 0.5f * angle_error + angle_speed;
    slope_speed += 0.05f * slope_error;
    slope += 0.3f * slope_error + slope_speed;
}

// Put the values of the block in the order of the packets. symbol_trust: for each OFDM symbol
void OfdmReceiver::order_values(const std::vector<float>& symbol_trust) {
    const std::size_t count = plan.data_carriers.size();
    values.clear();
    weights.clear();
    for (std::size_t place : plan.block_order) {
        const std::size_t carrier = plan.data_carriers[place % count];
        values.push_back(received[place / count][carrier]);
        weights.push_back(trust[carrier] * symbol_trust[place / count]);
    }
}

// The copies are added: each one alone can be too damaged
std::optional<PacketHeader> OfdmReceiver::read_block_header() const {
    IQ symbols(HEADER_SYMBOLS);
    std::vector<float> sure(HEADER_SYMBOLS);
    for (std::size_t i = 0; i < HEADER_SYMBOLS; i++) {
        std::complex<float> sum = 0;
        for (std::size_t place = i; place < HEADER_COPIES * HEADER_SYMBOLS; place += HEADER_SYMBOLS) {
            sum += weights[place] * values[place];
            sure[i] += weights[place];
        }
        symbols.set_iq(i, sum / std::max(sure[i], 1e-12f));
    }
    return decode_header(symbols, sure);
}

bool OfdmReceiver::Group::intact() const {
    return !received.empty() && std::all_of(received.begin(), received.end(), [](const ReceivedPacket& packet) { return packet.intact; });
}

std::vector<OfdmReceiver::Group> OfdmReceiver::find_groups(const PacketHeader& header) const {
    std::vector<Group> groups;
    std::size_t start = HEADER_COPIES * HEADER_SYMBOLS;
    std::size_t first = 0;
    for (std::size_t packets : make_groups(header.settings, header.packets)) {
        const std::size_t symbols = count_symbols(header.settings, packets);
        groups.push_back({next_header(header, first), packets, start, symbols, {}});
        start += symbols;
        first += packets;
    }
    if (start > values.size()) groups.clear();
    return groups;
}

void OfdmReceiver::decode_groups(std::vector<Group>& groups) const {
    // All at the same time: a damaged group takes many ms
    std::vector<std::pair<Group*, std::future<std::vector<ReceivedPacket>>>> decoding;
    for (Group& group : groups) {
        if (group.intact()) continue;
        const auto first = static_cast<std::ptrdiff_t>(group.start);
        const auto last = static_cast<std::ptrdiff_t>(group.start + group.symbols);
        decoding.emplace_back(&group, std::async(std::launch::async, decode_group, group.header, group.packets,
                                                 IQ(std::vector<std::complex<float>>(values.begin() + first, values.begin() + last)),
                                                 std::vector<float>(weights.begin() + first, weights.begin() + last)));
    }

    for (auto& [group, result] : decoding) {
        std::vector<ReceivedPacket> received_now = result.get();
        for (std::size_t i = 0; i < group->received.size(); i++) {
            if (group->received[i].intact) received_now[i] = group->received[i]; // keep what was already right
            else received_now[i].second_try = received_now[i].intact;
        }
        group->received = std::move(received_now);
    }
}

/**
 * When some packets are damaged, the others still help: once a packet is repaired, RX knows
 * exactly what was sent, so all its values become pilots. The channel is measured again with
 * them, and the damaged packets are decoded again. Each repaired packet helps the next ones.
 */
std::vector<ReceivedPacket> OfdmReceiver::decode_block() {
    // Trust the OFDM symbols with a sudden noise less. With few pilots, stay close to the average
    const float pilots = static_cast<float>(plan.settings.pilots);
    float average = 0.01f;
    for (float error : errors) average += error / static_cast<float>(errors.size());
    std::vector<float> symbol_trust;
    for (float error : errors) symbol_trust.push_back((pilots + 4) / (pilots * error + 4 * average));
    order_values(symbol_trust);

    const auto header = read_block_header();
    if (!header) return {};
    std::vector<Group> groups = find_groups(*header);
    decode_groups(groups);

    auto count_intact = [&] { return std::count_if(groups.begin(), groups.end(), [](const Group& group) { return group.intact(); }); };
    // First with what is known for sure, then with guesses too
    auto intact = count_intact();
    for (int useless = 0; intact < std::ssize(groups) && useless < 2;) {
        const std::vector<Samples> known = known_values(groups);
        improve_values(known, useless == 0 ? Guesses() : guess_values(known, QAM(header->settings.qam_order)));
        decode_groups(groups);
        useless = std::exchange(intact, count_intact()) == intact ? useless + 1 : 0;
    }

    std::vector<ReceivedPacket> packets;
    is_data.assign(values.size(), false);
    for (Group& group : groups) {
        for (std::size_t i = group.start; i < group.start + group.symbols; i++) is_data[plan.block_order[i]] = true;
        std::move(group.received.begin(), group.received.end(), std::back_inserter(packets));
    }
    return packets;
}

// --- Second decoding ---

// What TX has sent on each carrier of each OFDM symbol, 0 when it is not known
std::vector<OfdmPlan::Samples> OfdmReceiver::known_values(const std::vector<Group>& groups) const {
    const std::size_t count = plan.data_carriers.size();
    std::vector<Samples> known(received.size(), Samples(plan.settings.carriers));
    for (std::size_t symbol = 0; symbol < known.size(); symbol++) {
        for (std::size_t i = 0; i < plan.settings.carriers; i++) {
            if (plan.is_pilot[i]) known[symbol][i] = OfdmPlan::PILOT_LEVEL * plan.random_sign(symbol, i);
        }
    }
    auto add = [&](std::size_t place, std::complex<float> value) {
        const std::size_t shuffled = plan.block_order[place];
        known[shuffled / count][plan.data_carriers[shuffled % count]] = value;
    };

    // The header of the first group is the one of the block
    const IQ header = make_header_symbols(groups.front().header);
    for (std::size_t i = 0; i < HEADER_COPIES * HEADER_SYMBOLS; i++) add(i, header.get_iq(i % HEADER_SYMBOLS));

    for (const Group& group : groups) {
        if (!group.intact()) continue;
        Frames data;
        for (const ReceivedPacket& packet : group.received) data.push_back(packet.data);
        const IQ symbols = make_symbols(group.header.settings, data);
        for (std::size_t i = 0; i < group.symbols; i++) add(group.start + i, symbols.get_iq(i));
    }

    // TX has completed the block after the last packet
    for (std::size_t i = groups.back().start + groups.back().symbols; i < values.size(); i++) add(i, plan.random_sign(i / count, i % count));
    return known;
}

/**
 * The value that TX has probably sent when it is not known: the closest point. Not trusted when
 * it is almost as close to another point.
 */
OfdmReceiver::Guesses OfdmReceiver::guess_values(const std::vector<Samples>& known, const Modulation& modulation) const {
    const std::size_t count = plan.data_carriers.size();
    const float half_step = std::sqrt(1.5f / static_cast<float>(modulation.get_order() - 1)); // between two points
    Guesses guesses;
    guesses.values.assign(known.size(), Samples(plan.settings.carriers));
    guesses.trust.assign(known.size(), std::vector<float>(plan.settings.carriers));

    for (std::size_t i = 0; i < values.size(); i++) {
        const std::size_t symbol = plan.block_order[i] / count;
        const std::size_t carrier = plan.data_carriers[plan.block_order[i] % count];
        if (known[symbol][carrier] != 0.0f) continue;
        const std::complex<float> point = modulation.nearest(values[i]);
        const std::complex<float> error = values[i] - point;
        const float distance = std::max(std::abs(error.real()), std::abs(error.imag())) / half_step;
        guesses.values[symbol][carrier] = point;
        guesses.trust[symbol][carrier] = std::max(1 - distance, 0.0f);
    }
    return guesses;
}

/**
 * How the channel is different from the one measured with the training, for each OFDM symbol.
 *
 * When something moves, each carrier follows a smooth curve during the block:
 *
 *     change = a + b * t + c * (3 t^2 - 1) / 2 + ...        t: from -1 to 1
 *
 * terms: 1 when nothing moves, more to follow faster movements. Neighbour carriers are alike, so
 * they share what they know. part: use only the known values of this half, or all with -1
 */
std::vector<OfdmPlan::Samples> OfdmReceiver::measure_channel(const std::vector<Samples>& known, const Guesses& guesses, std::size_t terms, int part) const {
    const std::size_t carriers = plan.settings.carriers;
    using Curves = std::vector<Samples>; // a, then b, then c... for all the carriers

    // Legendre polynomials. The training is at -1, the last OFDM symbol at 1
    auto shape = [&](std::size_t place) {
        const float t = 2 * static_cast<float>(place) / static_cast<float>(known.size()) - 1;
        std::vector<float> result = {1, t};
        for (std::size_t n = 1; n + 1 < terms; n++) {
            const float order = static_cast<float>(n);
            result.push_back(((2 * order + 1) * t * result[n] - order * result[n - 1]) / (order + 1));
        }
        return result;
    };

    // Least squares: "products" says how much each carrier knows, "target" what it has seen
    Curves target(terms, Samples(carriers));
    std::vector<std::vector<float>> products(terms * terms, std::vector<float>(carriers));
    auto add = [&](const std::vector<float>& curve, std::size_t carrier, float weight, std::complex<float> value, std::complex<float> error) {
        const float power = weight * std::norm(value);
        const std::complex<float> seen = weight * error * std::conj(value);
        for (std::size_t p = 0; p < terms; p++) {
            target[p][carrier] += curve[p] * seen;
            for (std::size_t q = 0; q < terms; q++) products[p * terms + q][carrier] += curve[p] * curve[q] * power;
        }
    };

    // The training says "no change". It has twice the power of the data, two times
    for (std::size_t i = 0; i < carriers; i++) add(shape(0), i, 4, 1, 0);
    for (std::size_t symbol = 0; symbol < known.size(); symbol++) {
        const std::vector<float> curve = shape(symbol + 1);
        for (std::size_t i = 0; i < carriers; i++) {
            const std::complex<float> value = known[symbol][i];
            if (value != 0.0f) {
                if (part < 0 || (symbol + i) % 2 == static_cast<std::size_t>(part)) add(curve, i, 1, value, channel[i] * (received[symbol][i] - value));
            } else if (!guesses.trust.empty() && guesses.trust[symbol][i] > 0) {
                const std::complex<float> guess = guesses.values[symbol][i];
                add(curve, i, guesses.trust[symbol][i], guess, channel[i] * (received[symbol][i] - guess));
            }
        }
    }

    // Conjugate gradient: finds the smooth curves with the smallest error in a few steps
    const float caution = 0.05f; // stay close to 0 where almost nothing is known
    auto dot = [&](const Curves& a, const Curves& b) {
        double sum = 0;
        for (std::size_t p = 0; p < terms; p++) {
            for (std::size_t i = 0; i < carriers; i++) sum += (std::conj(a[p][i]) * b[p][i]).real();
        }
        return sum;
    };
    auto smooth_all = [&](Curves curves) {
        for (Samples& curve : curves) curve = smooth(curve);
        return curves;
    };

    Curves left = smooth_all(target);
    Curves direction = left;
    Curves result(terms, Samples(carriers));
    double size = dot(left, left);
    const double enough = 1e-4 * size;
    for (int step = 0; step < 20 && size > enough; step++) {
        const Curves smoothed = smooth_all(direction);
        Curves effect(terms, Samples(carriers));
        for (std::size_t p = 0; p < terms; p++) {
            for (std::size_t q = 0; q < terms; q++) {
                for (std::size_t i = 0; i < carriers; i++) effect[p][i] += products[p * terms + q][i] * smoothed[q][i];
            }
        }
        effect = smooth_all(effect);
        for (std::size_t p = 0; p < terms; p++) {
            for (std::size_t i = 0; i < carriers; i++) effect[p][i] += caution * direction[p][i];
        }

        const float length = static_cast<float>(size / dot(direction, effect));
        for (std::size_t p = 0; p < terms; p++) {
            for (std::size_t i = 0; i < carriers; i++) {
                result[p][i] += length * direction[p][i];
                left[p][i] -= length * effect[p][i];
            }
        }
        const float ratio = static_cast<float>(dot(left, left) / size);
        size *= ratio;
        for (std::size_t p = 0; p < terms; p++) {
            for (std::size_t i = 0; i < carriers; i++) direction[p][i] = left[p][i] + ratio * direction[p][i];
        }
    }
    result = smooth_all(result);

    std::vector<Samples> changes;
    for (std::size_t symbol = 0; symbol < known.size(); symbol++) {
        const std::vector<float> curve = shape(symbol + 1);
        Samples change(carriers);
        for (std::size_t p = 0; p < terms; p++) {
            for (std::size_t i = 0; i < carriers; i++) change[i] += curve[p] * result[p][i];
        }
        changes.push_back(std::move(change));
    }
    return changes;
}

// Correct the values of the block with a better channel, and measure the noise again
void OfdmReceiver::improve_values(const std::vector<Samples>& known, const Guesses& guesses) {
    const std::size_t carriers = plan.settings.carriers;

    // Does something move? Measure with one half of the known values, and look at the error on the other half
    std::size_t terms = 1;
    float smallest = std::numeric_limits<float>::max();
    for (std::size_t tried : {1, 2, 3, 5}) {
        const std::vector<Samples> changes = measure_channel(known, guesses, tried, 0);
        float error = 0;
        for (std::size_t symbol = 0; symbol < known.size(); symbol++) {
            for (std::size_t i = (symbol + 1) % 2; i < carriers; i += 2) {
                if (known[symbol][i] == 0.0f) continue;
                error += std::norm(channel[i] * received[symbol][i] - (channel[i] + changes[symbol][i]) * known[symbol][i]);
            }
        }
        if (error < smallest) {
            smallest = error;
            terms = tried;
        }
    }
    const std::vector<Samples> changes = measure_channel(known, guesses, terms, -1);

    // Noise of each carrier, then of each OFDM symbol compared to the others
    std::vector<float> noise(carriers), count(carriers);
    std::vector<Samples> left(known.size(), Samples(carriers)); // what is still wrong
    for (std::size_t symbol = 0; symbol < known.size(); symbol++) {
        for (std::size_t i = 0; i < carriers; i++) {
            if (known[symbol][i] == 0.0f) continue;
            left[symbol][i] = channel[i] * received[symbol][i] - (channel[i] + changes[symbol][i]) * known[symbol][i];
            noise[i] += std::norm(left[symbol][i]);
            count[i]++;
        }
    }
    std::vector<float> smooth_noise(carriers);
    for (std::size_t i = 0; i < carriers; i++) {
        // Start from the noise of the training, as if it was 4 values
        float sum = 4 * std::norm(channel[i]) / std::max(trust[i], 1e-12f);
        float total = 4;
        for (std::size_t k = i < 6 ? 0 : i - 6; k < std::min(i + 7, carriers); k++) {
            sum += noise[k];
            total += count[k];
        }
        smooth_noise[i] = sum / total + 1e-12f;
    }
    std::vector<float> symbol_noise;
    for (std::size_t symbol = 0; symbol < known.size(); symbol++) {
        float sum = 4;
        float total = 4;
        for (std::size_t i = 0; i < carriers; i++) {
            if (known[symbol][i] == 0.0f) continue;
            sum += std::norm(left[symbol][i]) / smooth_noise[i];
            total++;
        }
        symbol_noise.push_back(sum / total);
    }

    for (std::size_t i = 0; i < values.size(); i++) {
        const std::size_t symbol = plan.block_order[i] / plan.data_carriers.size();
        const std::size_t carrier = plan.data_carriers[plan.block_order[i] % plan.data_carriers.size()];
        const std::complex<float> now = channel[carrier] + changes[symbol][carrier];
        const float power = std::max(std::norm(now), 1e-12f);
        values[i] = channel[carrier] * received[symbol][carrier] * std::conj(now) / power;
        weights[i] = power / (smooth_noise[carrier] * symbol_noise[symbol]);
    }
}

std::vector<ReceivedPacket> OfdmReceiver::process(const std::vector<float>& sound) {
    filter_sound(sound);
    live_values.clear();
    std::vector<ReceivedPacket> packets;

    while (following || find_training()) {
        // Keep some room: the next samples are needed between the last ones
        while (errors.size() < plan.block_symbols && next_symbol_end() + TAPS < samples.size()) read_symbol(errors.size());
        if (errors.size() < plan.block_symbols) break;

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
