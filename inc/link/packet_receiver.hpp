#pragma once

#include "link/packet.hpp"

#include <complex>
#include <vector>

struct ReceivedPacket {
    PacketHeader header;
    Frame data;
    bool intact = false; // the checksum of the data is right
    IQ symbols;          // data symbols, after the corrections
    float repaired = 0;  // part of the bits repaired by the error correction, from 0 to 1. Only known when intact
    float quality = 0;   // signal power / error power of the symbols, in dB
};

/**
 * @class PacketReceiver
 * @brief Finds packets in a sound and decodes them.
 *
 * For each packet, the sync symbols are used to find its start and to compute a filter
 * (equalizer) that corrects the level, the phase, the timing and short echoes.
 */
class PacketReceiver {
    public:
        // carrier: frequency divided by the sample rate, same as the Upconverter
        explicit PacketReceiver(double carrier);

        // Give the next samples of the sound. Returns the packets completed by them
        std::vector<ReceivedPacket> process(const std::vector<float>& sound);
    private:
        using Samples = std::vector<std::complex<float>>;

        void filter_sound(const std::vector<float>& sound);
        float sync_match(std::size_t position) const;
        Samples compute_equalizer(std::size_t start) const;
        std::complex<float> equalize(const Samples& equalizer, std::size_t position) const;

        double carrier;
        double phase = 0;             // in turns, from 0 to 1
        std::vector<float> pulse;     // filter of the PulseShaper
        Samples unfiltered;           // sound shifted down to 0 Hz
        Samples samples;              // the same after the filter
        std::size_t search = 0;       // next position in samples to look for a sync
};
