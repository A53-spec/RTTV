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

        // Data values read by the last process(), before the end of their block
        const std::vector<std::complex<float>>& get_live_values() const { return live_values; }

        std::size_t get_damaged_count() const { return damaged_count; } // blocks without any packet found
        bool is_receiving() const { return following; }                 // in the middle of a block
    private:
        using Samples = OfdmPlan::Samples;

        void filter_sound(const std::vector<float>& sound);

        // Training
        bool find_training(); // false if more samples are needed
        std::vector<float> path_levels(std::size_t position, std::size_t count) const;
        std::size_t find_start(std::size_t position) const;
        void read_training(std::size_t start);
        double measure_speed(const Samples& first, const Samples& second) const;

        // Data
        Samples read_carriers(std::size_t position) const;
        std::size_t next_symbol_end() const;
        void read_symbol(std::size_t symbol);
        void reorder_block();
        std::optional<PacketHeader> read_header_copies(std::size_t start) const;
        std::vector<ReceivedPacket> decode_block();

        OfdmPlan plan;
        Samples expected;                 // samples of the training, energy of 1
        std::vector<Samples> smoothing;   // see make_smoothing()
        std::vector<float> interpolation; // see make_interpolation()

        // Sound -> samples at the OFDM rate, around 0 Hz
        double phase = 0;
        Samples unfiltered;
        Samples samples;
        std::size_t next = 0;             // position of the next search

        // Block being received
        bool following = false;
        double block_start = 0;           // position of the first copy of the training
        double turn = 0;                  // frequency error, in radians per sample
        double speed = 0;                 // of the other sound card: 0.0001 when it is slower by 100 parts per million
        Samples channel;                  // what the room and the sound cards do to each carrier
        std::vector<float> trust;         // of each carrier: signal / noise
        std::vector<float> levels, noise_levels;
        float angle = 0, angle_speed = 0; // of all the carriers, in radians
        float slope = 0, slope_speed = 0; // difference between two carriers

        // Values received, with how much they can be trusted
        std::vector<std::complex<float>> values;
        std::vector<float> weights;
        std::vector<float> errors;        // of the pilots, for each OFDM symbol
        std::size_t first_unreadable = 0; // first OFDM symbol where the noise hides the pilots
        std::vector<std::complex<float>> live_values;
        std::vector<bool> is_data;        // places in the last block that were not headers or padding

        std::size_t training_count = 0;
        std::size_t damaged_count = 0;
};
