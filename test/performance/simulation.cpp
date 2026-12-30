#include "performance/simulation.hpp"
#include <chrono>
#include <cmath>
#include <cstdio>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

static bool close(double value, double expected, double error) { return std::abs(value - expected) < error; }

static double q_function(double x) { return std::erfc(x / std::sqrt(2)) / 2; }

int main() {
    // Known limits
    CHECK(close(shannon_limit(1), 0, 0.001));
    CHECK(close(shannon_limit(2), 1.761, 0.001));
    CHECK(close(shannon_limit(0.001), -1.59, 0.01)); // nothing works below -1.59 dB
    CHECK(close(qam_limit(4, 1), 0.187, 0.01));      // QPSK with a rate of 1/2
    CHECK(close(qam_limit(4, 1.5), 1.626, 0.01));    // and 3/4
    CHECK(std::isinf(qam_limit(4, 2)));
    for (unsigned int order : {4, 16, 64, 256, 1024, 4096}) {
        const double bits = std::log2(order) / 2;
        CHECK(qam_limit(order, bits) >= shannon_limit(bits) && qam_limit(order, bits) < shannon_limit(bits) + 1.5);
    }

    CHECK(close(bits_per_symbol({4, InterleaverType::None, true, FecType::None}), 2, 0.001));
    CHECK(close(bits_per_symbol({64, InterleaverType::None, true, FecType::Ldpc12, LdpcType::Long}), 3, 0.001));

    // Without correction, the errors are the ones of the formula
    const CoderSettings qpsk = {4, InterleaverType::None, true, FecType::None};
    const CoderSettings qam16 = {16, InterleaverType::None, true, FecType::None};
    const double linear = std::pow(10, 0.6); // 6 dB
    const ErrorCount plain = count_errors(qpsk, 6, 1000, 1);
    CHECK(plain.packets == 1000 && plain.bits == 1000 * 192 * 8);
    CHECK(close(plain.ber() / q_function(std::sqrt(2 * linear)), 1, 0.1));
    const double x = std::sqrt(0.8 * linear);
    CHECK(close(count_errors(qam16, 6, 500, 1).ber() / (0.75 * q_function(x) + 0.5 * q_function(3 * x) - 0.25 * q_function(5 * x)), 1, 0.05));
    CHECK(count_errors(qpsk, 6, 10, 1).bad_bits == count_errors(qpsk, 6, 10, 1).bad_bits);

    // Whole curves: the codes are in the right order, and never better than the limit
    std::vector<Mode> modes = {link_mode(qpsk, 1000)};
    for (LdpcType type : {LdpcType::Regular, LdpcType::Irregular, LdpcType::Long}) modes.push_back(link_mode({4, InterleaverType::None, true, FecType::Ldpc12, type}, 1000));
    Simulation simulation(modes);
    for (int i = 0; i < 600 && !simulation.finished(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(simulation.finished());
    const std::vector<Curve> curves = simulation.get_curves();
    CHECK(curves.size() == 4);
    for (const Curve& curve : curves) std::printf("needed %.2f dB, limit %.2f dB\n", curve.needed(0.1), curve.limit);
    CHECK(curves[0].needed(0.1) > curves[1].needed(0.1) + 3);
    CHECK(curves[1].needed(0.1) > curves[2].needed(0.1) && curves[2].needed(0.1) > curves[3].needed(0.1));
    CHECK(curves[3].needed(0.1) > curves[3].limit);

    // Can be stopped at any time
    { Simulation stopped({link_mode(qpsk, 1000000)}); }

    // Very low rate: much stronger than the codes of the link, for each bit of data
    const Mode low = low_rate_mode(PROTOGRAPH_1_50, 1000, 100);
    CHECK(close(low.bits_per_symbol, 0.04, 1e-9));
    CHECK(low.count(2, 1).bad_packets == 0 && low.count(2, 1).bits == 1000);
    CHECK(low.count(-3, 1).bad_packets == 1);

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
