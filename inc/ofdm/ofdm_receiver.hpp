#pragma once

#include "link/packet.hpp"
#include "ofdm/ofdm.hpp"

#include <optional>

/**
 * @class OfdmReceiver
 * @brief Finds OFDM packets in a sound and decodes them.
 */
class OfdmReceiver {
    public:
        explicit OfdmReceiver(const OfdmSettings& settings = {});

        // Give the next samples of the sound. Returns the packets completed by them
        std::vector<ReceivedPacket> process(const std::vector<float>& sound);

        // What the last training has shown, to choose the settings. Empty before the first one.
        // One value per carrier, in dB
        const std::vector<float>& get_levels() const { return levels; }
        const std::vector<float>& get_noise() const { return noise_levels; }
        std::size_t get_training_count() const { return training_count; }
    private:
        using Samples = OfdmPlan::Samples;

        void filter_sound(const std::vector<float>& sound);

        bool find_training();                         // false if more samples are needed
        float path_level(std::size_t position) const; // energy received by a path that starts here
        bool is_training(std::size_t position) const;
        std::size_t find_start(std::size_t position) const;
        void read_training(std::size_t start);
        Samples read_carriers(std::size_t position) const; // position of the first sample after the prefix
        void read_symbol();
        bool read_header_copies();
        void decode_packets(std::vector<ReceivedPacket>& packets);

        OfdmPlan plan;
        Samples expected;               // samples of the training, conjugated, energy of 1
        std::vector<Samples> smoothing; // see make_smoothing()

        // Sound -> samples at the OFDM rate, around 0 Hz
        double phase = 0;
        Samples unfiltered;
        Samples samples;
        std::size_t next = 0; // position of the next search, or of the next OFDM symbol

        // After a training
        bool following = false;
        double turn = 0;                 // frequency error, in radians per sample
        Samples channel;                 // what the room and the sound cards do to each carrier
        std::vector<float> trust;        // of each carrier: signal / noise
        std::vector<float> levels, noise_levels;
        std::size_t training_count = 0;
        std::size_t symbol = 0;          // number of the next OFDM symbol
        float angle = 0, angle_speed = 0; // of all the carriers, in radians
        float slope = 0, slope_speed = 0; // difference between two carriers

        // Values received since the start of the packet, with how much they can be trusted
        std::vector<std::complex<float>> values;
        std::vector<float> weights;
        std::size_t values_start = 0;    // position of the OFDM symbol of the first value
        std::optional<PacketHeader> header;
};
