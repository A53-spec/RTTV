#pragma once

#include "audio/audio_device.hpp"

#include <string>
#include <vector>

/**
 * @class AudioPanel
 * @brief Plays the signal on the speaker, records the microphone, and shows their settings.
 */
class AudioPanel {
    public:
        void update(); // moves the samples: call it at every refresh

        // Settings: device, volume, level
        void show_speaker();
        void show_microphone();

        // Speaker. While it is on, give samples whenever signal_missing() > 0
        void start_signal();
        void stop_signal();
        bool is_playing_signal() const;
        bool signal_finished() const; // everything given was heard
        std::size_t signal_missing() const;
        std::size_t signal_waiting() const; // samples given and not heard yet
        void add_signal(const std::vector<float>& samples);
        void clear_signal(); // forget what is waiting, the speaker stays on

        // Microphone
        void set_listening(bool on);
        bool is_listening() const;
        const std::vector<float>& get_heard() const; // samples received in the last update()
    private:
        enum class Source { Nothing, Tone, Signal };

        void play(Source new_source);

        AudioDevice audio;
        int input_device = AudioDevice::DEFAULT;
        int output_device = AudioDevice::DEFAULT;
        std::string input_error;
        std::string output_error;

        // Speaker
        Source source = Source::Nothing;
        float volume = 0.2f;
        float gain = 0;            // follows the volume slowly, to avoid clicks
        double phase = 0;          // of the test tone
        std::vector<float> signal; // samples waiting for the speaker
        std::size_t silence = 0;   // samples played since the end of the signal

        // Microphone
        std::vector<float> heard;
        float level = 0;           // highest recent sample
};
