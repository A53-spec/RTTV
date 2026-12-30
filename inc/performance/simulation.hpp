#pragma once

#include "link/frame_coder.hpp"

#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

/*
 * How many errors are left after the error correction, for a known amount of noise.
 *
 * Only the coding is tested: random packets -> FrameCoder -> noise -> FrameCoder. No sound, no
 * echo, and RX knows exactly where the symbols are.
 *
 * The noise is given as Eb/N0, in dB: energy for each bit of data / noise. A strong code sends
 * more bits, so each one gets less energy: this makes the comparison between the codes fair.
 */

struct ErrorCount {
    uint64_t packets = 0;
    uint64_t bad_packets = 0; // at least one wrong bit
    uint64_t bits = 0;
    uint64_t bad_bits = 0;

    double ber() const { return bits == 0 ? 0 : static_cast<double>(bad_bits) / static_cast<double>(bits); }          // bit error rate
    double fer() const { return packets == 0 ? 0 : static_cast<double>(bad_packets) / static_cast<double>(packets); } // frame (packet) error rate
    ErrorCount& operator+=(const ErrorCount& other);
};

// Bits of data in each symbol
double bits_per_symbol(const CoderSettings& settings);

// Send this number of LDPC blocks. Same seed = same data and noise
ErrorCount count_errors(const CoderSettings& settings, double eb_n0, std::size_t blocks, uint32_t seed);

// Smallest Eb/N0 that a perfect code would need (Shannon), in dB: with any signal, and with the
// points of this QAM. The second one shows how good a code is
double shannon_limit(double bits_per_symbol);
double qam_limit(unsigned int qam_order, double bits_per_symbol); // infinity without error correction

struct Curve {
    struct Point {
        double eb_n0 = 0; // dB
        ErrorCount errors;
    };

    CoderSettings settings;
    double shannon = 0; // dB
    double limit = 0;   // dB, see qam_limit()
    std::vector<Point> points; // the last ones can have no packets
    bool finished = false;

    // Eb/N0 where this part of the packets is lost, in dB. NaN when it is not known yet
    double needed(double fer) const;
};

/**
 * @class Simulation
 * @brief Measures several curves at the same time, on most of the processor.
 */
class Simulation {
    public:
        // max_packets: for each point. More = rarer errors can be seen
        Simulation(const std::vector<CoderSettings>& settings, uint64_t max_packets);
        ~Simulation(); // stops it

        std::vector<Curve> get_curves() const; // what is known now
        bool finished() const;
    private:
        void work(uint32_t seed);
        bool point_done(const Curve::Point& point) const;
        Curve::Point* choose_point(Curve& curve) const; // null when the curve is finished

        uint64_t max_packets;
        mutable std::mutex mutex; // for everything below
        std::vector<Curve> curves;
        std::vector<double> time_used; // for each curve, in seconds
        bool stopping = false;
        std::vector<std::jthread> workers;
};
