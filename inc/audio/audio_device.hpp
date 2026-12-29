#pragma once

#include <cstddef>
#include <expected>
#include <memory>
#include <string>
#include <vector>

/**
 * @class AudioDevice
 * @brief Microphone input and speaker output, one channel at 48 kHz.
 *
 * The sound card runs in its own thread. read() and write() only use buffers of one
 * second, so they never wait. Samples go from -1 to 1.
 */
class AudioDevice {
    public:
        static constexpr unsigned int SAMPLE_RATE = 48000;
        static constexpr int DEFAULT = -1; // device chosen in the system settings

        // silent: use a fake sound card, for the tests
        explicit AudioDevice(bool silent = false);
        ~AudioDevice();

        // Update the lists of devices. An index in a list can be given to start_...()
        void refresh();
        const std::vector<std::string>& input_names() const;
        const std::vector<std::string>& output_names() const;

        // Microphone
        std::expected<void, std::string> start_input(int device = DEFAULT);
        void stop_input();
        bool input_running() const;
        std::vector<float> read(); // everything heard since the last call

        // Speaker. It plays silence when there is nothing left to play
        std::expected<void, std::string> start_output(int device = DEFAULT);
        void stop_output();
        bool output_running() const;
        std::size_t write(const std::vector<float>& samples); // returns how many samples fit
        std::size_t queued() const;                           // samples not played yet
    private:
        struct Implementation; // hides miniaudio, which is a very big header
        std::unique_ptr<Implementation> impl;
};
