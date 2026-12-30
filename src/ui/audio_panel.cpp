#include "ui/audio_panel.hpp"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

static const std::size_t PLAY_AHEAD = AudioDevice::SAMPLE_RATE * 3 / 10; // 0.3 s, so a slow refresh is not heard
static const std::size_t END_DELAY = AudioDevice::SAMPLE_RATE / 2;   // the sound card also has its own buffer
static const double TONE = 1000;                                     // Hz

static float to_db(float amplitude) {
    return 20.0f * std::log10(std::max(amplitude, 1e-5f));
}

void AudioPanel::update() {
    heard = audio.read();
    float highest = 0;
    for (float sample : heard) highest = std::max(highest, std::abs(sample));
    level = audio.input_running() ? std::max(highest, level * 0.95f) : 0;

    if (!audio.output_running()) return;

    // Fill the speaker buffer up to PLAY_AHEAD
    std::vector<float> samples(PLAY_AHEAD - std::min(PLAY_AHEAD, audio.queued()));
    const std::size_t from_signal = std::min(samples.size(), signal.size());

    for (std::size_t i = 0; i < samples.size(); i++) {
        gain += (volume - gain) * 0.002f;
        if (source == Source::Tone) samples[i] = gain * static_cast<float>(std::sin(phase));
        if (i < from_signal) samples[i] = gain * signal[i];
        phase = std::fmod(phase + 2 * std::numbers::pi * TONE / AudioDevice::SAMPLE_RATE, 2 * std::numbers::pi);
    }

    signal.erase(signal.begin(), signal.begin() + static_cast<std::ptrdiff_t>(from_signal));
    silence = from_signal > 0 ? 0 : silence + samples.size();
    audio.write(samples);
}

// --- Speaker ---

void AudioPanel::play(Source new_source) {
    source = new_source;
    signal.clear();
    silence = 0;
    gain = source == Source::Signal ? volume : 0; // a fade-in would damage the first packets

    if (source == Source::Nothing) {
        audio.stop_output();
        return;
    }

    const auto result = audio.start_output(output_device);
    output_error = result ? "" : result.error();
    if (!result) source = Source::Nothing;
}

void AudioPanel::start_signal() { play(Source::Signal); }

void AudioPanel::stop_signal() {
    if (source == Source::Signal) play(Source::Nothing);
}

bool AudioPanel::is_playing_signal() const {
    return source == Source::Signal && audio.output_running();
}

bool AudioPanel::signal_finished() const {
    return signal.empty() && silence > END_DELAY;
}

std::size_t AudioPanel::signal_waiting() const { return audio.queued() + signal.size(); }

std::size_t AudioPanel::signal_missing() const {
    const std::size_t ready = signal_waiting();
    return is_playing_signal() && ready < PLAY_AHEAD ? PLAY_AHEAD - ready : 0;
}

void AudioPanel::add_signal(const std::vector<float>& samples) {
    signal.insert(signal.end(), samples.begin(), samples.end());
}

void AudioPanel::clear_signal() { signal.clear(); }

// --- Microphone ---

void AudioPanel::set_listening(bool on) {
    input_error.clear();
    if (!on) {
        audio.stop_input();
        return;
    }

    const auto result = audio.start_input(input_device);
    input_error = result ? "" : result.error();
}

bool AudioPanel::is_listening() const { return audio.input_running(); }
const std::vector<float>& AudioPanel::get_heard() const { return heard; }

// --- Interface ---

// List of devices. Returns true when another one is chosen
static bool choose_device(const char* label, const std::vector<std::string>& names, int& device) {
    // A device can disappear from the list
    if (device >= static_cast<int>(names.size())) device = AudioDevice::DEFAULT;

    auto name_of = [&](int index) { return index == AudioDevice::DEFAULT ? "System default" : names[static_cast<std::size_t>(index)].c_str(); };
    bool changed = false;

    if (ImGui::BeginCombo(label, name_of(device))) {
        for (int i = AudioDevice::DEFAULT; i < static_cast<int>(names.size()); i++) {
            ImGui::PushID(i); // two devices can have the same name
            if (ImGui::Selectable(name_of(i), i == device) && i != device) {
                device = i;
                changed = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }

    return changed;
}

static void show_error(const std::string& error) {
    if (!error.empty()) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", error.c_str());
}

void AudioPanel::show_speaker() {
    ImGui::SetNextItemWidth(330);
    if (choose_device("Speaker", audio.output_names(), output_device) && source != Source::Nothing) {
        // Continue on the new device
        std::vector<float> waiting;
        std::swap(waiting, signal);
        play(source);
        std::swap(waiting, signal);
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) {
        audio.refresh();
        input_device = AudioDevice::DEFAULT; // the numbers can change
        output_device = AudioDevice::DEFAULT;
    }

    ImGui::SetNextItemWidth(150);
    ImGui::SliderFloat("Volume", &volume, 0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);

    bool tone = source == Source::Tone;
    ImGui::SameLine(248);
    ImGui::BeginDisabled(source == Source::Signal);
    if (ImGui::Checkbox("Test tone", &tone)) play(tone ? Source::Tone : Source::Nothing);
    ImGui::EndDisabled();
    show_error(output_error);
}

void AudioPanel::show_microphone() {
    ImGui::SetNextItemWidth(330);
    if (choose_device("Microphone", audio.input_names(), input_device) && audio.input_running()) set_listening(true);

    // From -60 dB (quiet) to 0 dB (too loud)
    char text[32];
    std::snprintf(text, sizeof(text), "%.0f dB", to_db(level));
    ImGui::ProgressBar(std::clamp(to_db(level) / 60 + 1, 0.0f, 1.0f), ImVec2(330, 0), text);
    ImGui::SameLine();
    ImGui::Text("Level");
    show_error(input_error);
}
