#include "performance/simulation.hpp"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <random>

static const std::size_t POINTS_AHEAD = 4;  // measured at the same time on a curve
static const std::size_t MAX_POINTS = 100;

ErrorCount& ErrorCount::operator+=(const ErrorCount& other) {
    packets += other.packets;
    bad_packets += other.bad_packets;
    bits += other.bits;
    bad_bits += other.bad_bits;
    return *this;
}

// Packets in each LDPC block
static std::size_t block_packets(const CoderSettings& settings) {
    const bool ldpc = settings.fec != FecType::None && settings.fec != FecType::Conv34;
    return ldpc && settings.ldpc == LdpcType::Long ? 4 : 1;
}

double bits_per_symbol(const CoderSettings& settings) {
    const std::size_t bytes = block_packets(settings) * LDPC_DATA_SIZE;
    return static_cast<double>(bytes * 8) / static_cast<double>(FrameCoder(settings).count_symbols(bytes));
}

static uint64_t count_wrong_bits(const Frame& sent, const Frame& received, std::size_t start, std::size_t size) {
    uint64_t wrong = 0;
    for (std::size_t i = start; i < start + size; i++) wrong += static_cast<uint64_t>(std::popcount(static_cast<uint8_t>(sent[i] ^ received[i])));
    return wrong;
}

ErrorCount count_errors(const CoderSettings& settings, double eb_n0, std::size_t blocks, uint32_t seed) {
    FrameCoder coder(settings);
    const std::size_t packets = block_packets(settings);

    // The symbols have an energy of 1. Half of the noise is on I, half on Q
    const double noise = 1 / (std::pow(10, eb_n0 / 10) * bits_per_symbol(settings));
    std::mt19937 rng(seed);
    std::normal_distribution<float> random(0, static_cast<float>(std::sqrt(noise / 2)));

    ErrorCount count;
    for (std::size_t block = 0; block < blocks; block++) {
        Frame data(packets * LDPC_DATA_SIZE);
        for (std::size_t i = 0; i < data.getsize(); i++) data[i] = static_cast<uint8_t>(rng());

        IQ symbols = coder.encode({data});
        for (std::size_t i = 0; i < symbols.getsize(); i++) {
            const float I = random(rng);
            const float Q = random(rng);
            symbols.set_iq(i, symbols.get_iq(i) + std::complex<float>(I, Q));
        }
        const Frame received = coder.decode(symbols, 1, data.getsize())[0];

        for (std::size_t packet = 0; packet < packets; packet++) {
            const uint64_t wrong = count_wrong_bits(data, received, packet * LDPC_DATA_SIZE, LDPC_DATA_SIZE);
            count += {1, wrong > 0, LDPC_DATA_SIZE * 8, wrong};
        }
    }
    return count;
}

// --- Modes ---

Mode link_mode(const CoderSettings& settings, uint64_t max_packets) {
    Mode mode;
    mode.qam_order = settings.qam_order;
    mode.bits_per_symbol = bits_per_symbol(settings);
    mode.step = settings.fec == FecType::None ? 0.5 : 0.25;
    mode.max_packets = max_packets;
    mode.count = [settings](double eb_n0, uint32_t seed) { return count_errors(settings, eb_n0, 16 / block_packets(settings), seed); };
    return mode;
}

Mode low_rate_mode(const Protograph& protograph, std::size_t copies, uint64_t max_packets) {
    const auto code = std::make_shared<const ProtographLDPC>(protograph, copies);
    const double rate = static_cast<double>(code->data_bits()) / static_cast<double>(code->block_bits());

    Mode mode;
    mode.bits_per_symbol = 2 * rate;
    mode.step = 0.05; // the curves are very steep
    mode.enough_errors = 30;
    mode.max_packets = max_packets;
    mode.count = [code, rate](double eb_n0, uint32_t seed) {
        // +1 or -1 is sent, with this noise power
        const float noise = static_cast<float>(1 / (2 * rate * std::pow(10, eb_n0 / 10)));
        std::mt19937 rng(seed);
        std::normal_distribution<float> random(0, std::sqrt(noise));

        Frame data(code->data_bits() / 8);
        for (std::size_t i = 0; i < data.getsize(); i++) data[i] = static_cast<uint8_t>(rng());
        const Frame coded = code->encode(data);

        std::vector<float> soft_bits(code->block_bits());
        for (std::size_t i = 0; i < soft_bits.size(); i++) {
            const float received = (coded.getbit(i / 8, i % 8) ? -1.0f : 1.0f) + random(rng);
            soft_bits[i] = 2 * received / noise;
        }
        const uint64_t wrong = count_wrong_bits(data, code->decode(soft_bits), 0, data.getsize());
        return ErrorCount{1, wrong > 0, data.getsize() * 8, wrong};
    };
    return mode;
}

// --- Limits ---

double shannon_limit(double bits_per_symbol) {
    return 10 * std::log10((std::pow(2, bits_per_symbol) - 1) / bits_per_symbol);
}

/**
 * Bits of information that one axis of the QAM can carry with this noise (mutual information).
 * sigma: of the noise, when two levels have a distance of 2.
 */
static double axis_information(int levels, double sigma) {
    double lost = 0;
    for (int sent = 0; sent < levels / 2; sent++) { // the other half is the same
        const double step = 0.2;
        for (double n = -6; n <= 6; n += step) {
            double sum = 0;
            for (int other = 0; other < levels; other++) {
                const double distance = 2 * (sent - other) / sigma;
                sum += std::exp(-(distance * distance + 2 * distance * n) / 2);
            }
            lost += std::log2(sum) * std::exp(-n * n / 2) / std::sqrt(2 * std::numbers::pi) * step;
        }
    }
    return std::log2(levels) - lost / (levels / 2);
}

double qam_limit(unsigned int qam_order, double bits_per_symbol) {
    if (bits_per_symbol >= std::log2(qam_order) - 1e-6) return std::numeric_limits<double>::infinity();

    // Smaller and smaller interval around the answer. The QAM is never better than Shannon
    const int levels = static_cast<int>(std::lround(std::sqrt(qam_order)));
    const double energy = 2.0 * (qam_order - 1) / 3; // of the symbols, with a distance of 2 between the levels
    double low = shannon_limit(bits_per_symbol);
    double high = low + 30;
    while (high - low > 0.001) {
        const double middle = (low + high) / 2;
        const double noise = energy / (std::pow(10, middle / 10) * bits_per_symbol);
        const bool enough = 2 * axis_information(levels, std::sqrt(noise / 2)) >= bits_per_symbol;
        (enough ? high : low) = middle;
    }
    return high;
}

// --- Curves ---

double Curve::needed(double fer) const {
    for (std::size_t i = 1; i < points.size(); i++) {
        const double before = points[i - 1].errors.fer();
        const double after = points[i].errors.fer();
        if (before < fer || after > fer || after == 0) continue;
        if (before == after) return points[i].eb_n0;

        // Straight line on the graph
        const double part = std::log(before / fer) / std::log(before / after);
        return std::lerp(points[i - 1].eb_n0, points[i].eb_n0, part);
    }
    return std::numeric_limits<double>::quiet_NaN();
}

Simulation::Simulation(const std::vector<Mode>& modes) {
    for (const Mode& mode : modes) {
        Curve curve = {mode, shannon_limit(mode.bits_per_symbol), qam_limit(mode.qam_order, mode.bits_per_symbol), {}, false};

        // Nothing works below the limit: start there
        const double start = std::ceil((std::isfinite(curve.limit) ? curve.limit : curve.shannon) / mode.step);
        for (std::size_t i = 0; i < MAX_POINTS; i++) curve.points.push_back({(start + static_cast<double>(i)) * mode.step, {}});
        curves.push_back(std::move(curve));
    }
    time_used.resize(curves.size());

    // Leave some of the processor for the window and the other programs
    const unsigned int cores = std::thread::hardware_concurrency();
    for (unsigned int i = 0; i < std::max(cores, 3u) - 2; i++) workers.emplace_back([this, i] { work(i + 1); });
}

Simulation::~Simulation() {
    const std::lock_guard lock(mutex);
    stopping = true;
    // The workers stop after their current packets: jthread waits for them
}

std::vector<Curve> Simulation::get_curves() const {
    const std::lock_guard lock(mutex);
    return curves;
}

bool Simulation::finished() const {
    const std::lock_guard lock(mutex);
    return std::all_of(curves.begin(), curves.end(), [](const Curve& curve) { return curve.finished; });
}

// The least known of the next points. The curve stops at the first point without errors
Curve::Point* Simulation::choose_point(Curve& curve) const {
    Curve::Point* best = nullptr;
    std::size_t waiting = 0;
    for (Curve::Point& point : curve.points) {
        if (point.errors.bad_packets >= curve.mode.enough_errors || point.errors.packets >= curve.mode.max_packets) {
            if (point.errors.bad_packets == 0) break;
            continue;
        }
        if (!best || point.errors.packets < best->errors.packets) best = &point;
        if (++waiting == POINTS_AHEAD) break;
    }
    return best;
}

void Simulation::work(uint32_t seed) {
    while (true) {
        std::function<ErrorCount(double, uint32_t)> count;
        double eb_n0 = 0;
        std::size_t curve_index = 0;
        std::size_t point_index = 0;
        {
            // The curve that had the least time
            const std::lock_guard lock(mutex);
            if (stopping) return;
            Curve::Point* point = nullptr;
            for (std::size_t i = 0; i < curves.size(); i++) {
                if (curves[i].finished || (point && time_used[i] >= time_used[curve_index])) continue;
                Curve::Point* candidate = choose_point(curves[i]);
                if (!candidate) {
                    curves[i].finished = true;
                    continue;
                }
                point = candidate;
                curve_index = i;
            }
            if (!point) return; // everything is finished
            count = curves[curve_index].mode.count;
            eb_n0 = point->eb_n0;
            time_used[curve_index] += 0.01; // the next worker takes another curve
            point_index = static_cast<std::size_t>(point - curves[curve_index].points.data());
        }

        const auto start = std::chrono::steady_clock::now();
        const ErrorCount errors = count(eb_n0, seed);
        seed += 1000; // never the same noise again: there are fewer workers than that
        const double time = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

        const std::lock_guard lock(mutex);
        curves[curve_index].points[point_index].errors += errors;
        time_used[curve_index] += time;
    }
}
