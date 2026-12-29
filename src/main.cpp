#include "image/image_codec.hpp"
#include "link/packet_receiver.hpp"
#include "signal/pulse_shaper.hpp"
#include "signal/spectrum.hpp"
#include "signal/upconverter.hpp"
#include "ui/audio_panel.hpp"
#include "ui/file_dialog.hpp"
#include "ui/widgets.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <string>

static const std::size_t FRAME_SIZE = PACKET_DATA_SIZE;
static const std::size_t MAX_IMAGE_SIDE = 256;  // pixels, bigger images are made smaller
static const std::size_t MAX_POINTS = 8000;     // points kept on each constellation
static const std::size_t SPECTRUM_SIZE = 2048;
static const std::size_t PREVIEW_FRAMES = 16;   // shown by TX when nothing is sent
static const double RATE_TIME = 3;              // seconds used to measure the speed of RX
static const double CARRIER = 10000;            // Hz, the sound goes from 2.5 to 17.5 kHz

static const char* INTERLEAVER_NAMES[] = {"None", "Block", "Random"}; // same order as InterleaverType
static const char* FEC_NAMES[] = {"None", "Convolutional 3/4", "LDPC 3/4", "LDPC 1/2"}; // same order as FecType

static const char* COMPRESSION_NAMES[] = {"None", "High quality", "Medium quality", "Low quality"};
static const int COMPRESSION_QUALITIES[] = {0, 85, 50, 20}; // for compress_image(), 0 = not compressed

// What one side (TX or RX) shows
struct Side {
    Image image;
    Texture texture;
    std::deque<std::complex<float>> points;
    std::vector<float> recent;   // samples of the sound not in the spectrum yet
    std::vector<float> spectrum; // 0 to 24 kHz
    Waterfall waterfall;

    void clear_plots() {
        points.clear();
        recent.clear();
        spectrum.clear();
        waterfall.clear();
    }

    void add_points(const IQ& symbols) {
        for (std::size_t i = 0; i < symbols.getsize(); i++) points.push_back(symbols.get_iq(i));
        while (points.size() > MAX_POINTS) points.pop_front();
    }

    void add_sound(const std::vector<float>& sound) {
        recent.insert(recent.end(), sound.begin(), sound.end());

        while (recent.size() >= SPECTRUM_SIZE) {
            add_spectrum();
            recent.erase(recent.begin(), recent.begin() + SPECTRUM_SIZE);
        }
    }

    // From the first SPECTRUM_SIZE samples
    void add_spectrum() {
        IQ signal(SPECTRUM_SIZE);
        for (std::size_t i = 0; i < SPECTRUM_SIZE; i++) signal.set_i(i, recent[i]);
        std::vector<float> power = power_spectrum(signal, SPECTRUM_SIZE);

        // Sound is a real signal: both halves are the same, keep 0 to 24 kHz.
        // Scaled so that the loudest possible tone is at 0 dB
        const std::size_t half = SPECTRUM_SIZE / 2;
        power.erase(power.begin(), power.begin() + half);
        for (float& value : power) value *= 6.0f / static_cast<float>(SPECTRUM_SIZE);
        waterfall.add_line(power);

        // Average with the previous ones, or the curve moves too much to be read
        if (spectrum.empty()) spectrum = power;
        for (std::size_t i = 0; i < half; i++) spectrum[i] = 0.7f * spectrum[i] + 0.3f * power[i];
    }
};

struct App {
    AudioPanel audio;
    Side tx;
    Side rx;
    FileDialog dialog;
    std::string error; // of the image file
    char path[1024] = "";

    // TX
    CoderSettings settings{.fec = FecType::Ldpc34};
    QAM tx_modulation{settings.qam_order};
    PulseShaper pulse_shaper;
    Upconverter upconverter{CARRIER / AudioDevice::SAMPLE_RATE};
    int compression = 2;      // index in COMPRESSION_QUALITIES
    Frames frames;            // the image
    std::size_t position = 0; // next frame to send
    bool sending = false;
    bool repeat = true;
    double packet_time = 1;   // length of the last packet made, in seconds

    // RX. Everything comes from the microphone, nothing from TX
    PacketReceiver receiver{CARRIER / AudioDevice::SAMPLE_RATE};
    PacketHeader last_header;
    QAM rx_modulation{4};
    std::size_t packets = 0;
    std::size_t damaged = 0;
    float quality = 0;        // dB
    float repaired = 0;       // part of the bits, in the last intact packet
    double last_packet = 0;   // time, in seconds
    std::deque<double> intact_times; // of the last intact packets
    std::string save_message;
    bool save_failed = false;

    App() {
        get_fec(FecType::Ldpc34); // build them now, not in the middle of an image
        get_fec(FecType::Ldpc12);
        set_image(test_image());
        rx.image = Image(tx.image.width, tx.image.height); // black until something is received
        clear_rx();
    }

    // Called at every refresh
    void update() {
        if (audio.is_playing_signal()) {
            // The speaker gives the pace: send only what it needs
            while (sending && audio.signal_missing() > 0) send_frame();

            if (!sending) {
                audio.add_signal(upconverter.finish());
                if (audio.signal_finished()) audio.stop_signal();
            }
        } else {
            sending = false; // the speaker was stopped or unplugged
            upconverter.finish();
        }

        if (const auto file = dialog.file_to_open()) open_file(*file);
        if (const auto file = dialog.file_to_save()) save_received(*file);

        audio.update();
        if (!audio.get_heard().empty()) receive();
    }

    // --- TX ---

    void set_image(const Image& image) {
        tx.image = image;
        prepare_frames();
    }

    void prepare_frames() {
        const int quality = COMPRESSION_QUALITIES[compression];
        Image shown = tx.image;

        if (quality == 0) {
            frames = image_to_frames(tx.image, FRAME_SIZE);
        } else {
            frames = compress_image(tx.image, quality, FRAME_SIZE);
            for (const Frame& frame : frames) decompress_frame(shown, frame); // what RX will see
        }

        tx.texture.update(shown);
        position = 0;
        refresh_tx();
    }

    void open_file(const std::string& filename) {
        std::snprintf(path, sizeof(path), "%s", filename.c_str());

        auto image = load_image(filename, MAX_IMAGE_SIDE);
        error = image ? "" : image.error();
        if (image) set_image(*image);
    }

    // Show the signal of the new image or settings, even when nothing is sent
    void refresh_tx() {
        tx_modulation = QAM(settings.qam_order);
        tx.clear_plots();
        if (sending) return; // the next packets will be shown

        Upconverter preview(CARRIER / AudioDevice::SAMPLE_RATE);
        const std::size_t count = std::min(PREVIEW_FRAMES, frames.size());
        for (std::size_t i = 0; i < count; i++) make_sound(i * frames.size() / count, preview); // from the whole image
    }

    void start_sending() {
        if (position >= frames.size()) position = 0;
        if (!audio.is_playing_signal()) audio.start_signal();
        sending = audio.is_playing_signal();
        tx.clear_plots();
        if (!sending) refresh_tx();
    }

    void send_frame() {
        if (position >= frames.size()) position = 0;
        audio.add_signal(make_sound(position, upconverter));

        position++;
        if (position >= frames.size() && !repeat) sending = false;
    }

    // Sound of one frame. It is also added to the TX plots
    std::vector<float> make_sound(std::size_t index, Upconverter& converter) {
        const PacketHeader header = {settings, static_cast<uint16_t>(tx.image.width), static_cast<uint16_t>(tx.image.height),
                                     static_cast<uint16_t>(index), 0, COMPRESSION_QUALITIES[compression] != 0};
        const IQ symbols = make_packet(header, frames[index]);
        const std::vector<float> sound = converter.convert(pulse_shaper.shape(symbols), symbols.getsize() * PulseShaper::SAMPLES_PER_SYMBOL);

        const std::size_t data_start = sync_symbols().size() + HEADER_SYMBOLS;
        tx.add_points(symbols.slice(data_start, symbols.getsize() - data_start));
        tx.add_sound(sound);
        packet_time = static_cast<double>(sound.size()) / AudioDevice::SAMPLE_RATE;
        return sound;
    }

    // Speed of the image data, without the sync and the header, in kbit/s
    double tx_speed() const { return FRAME_SIZE * 8 / packet_time / 1000; }

    // --- RX ---

    void clear_rx() {
        std::fill(rx.image.pixels.begin(), rx.image.pixels.end(), uint8_t{0});
        rx.texture.update(rx.image);
        rx.clear_plots();
        packets = 0;
        damaged = 0;
        repaired = 0;
        intact_times.clear();
        save_message.clear();
    }

    // Speed really received, only counting the intact packets, in kbit/s
    double rx_speed() const {
        if (intact_times.size() < 2 || glfwGetTime() - intact_times.back() > 1) return 0;
        const double time = intact_times.back() - intact_times.front();
        return time > 0 ? static_cast<double>(intact_times.size() - 1) * FRAME_SIZE * 8 / time / 1000 : 0;
    }

    void ask_save() {
        char name[64];
        const std::time_t now = std::time(nullptr);
        std::strftime(name, sizeof(name), "rttv_%Y-%m-%d_%H-%M-%S.png", std::localtime(&now));

        if (FileDialog::available()) dialog.save_image(name);
        else save_received(name); // in the current folder
    }

    void save_received(std::string filename) {
        std::filesystem::path file(filename);
        save_failed = true;

        // The save window only asks before replacing the exact name that was typed
        if (file.extension() != ".png" && file.extension() != ".PNG") {
            file += ".png";
            if (std::filesystem::exists(file)) {
                save_message = file.filename().string() + " already exists";
                return;
            }
        }

        const auto result = save_png(rx.image, file.string());
        save_failed = !result;
        save_message = result ? "Saved: " + file.string() : result.error();
    }

    void set_listening(bool on) {
        audio.set_listening(on);
        if (on) {
            receiver = PacketReceiver(CARRIER / AudioDevice::SAMPLE_RATE);
            clear_rx();
        }
    }

    // Decode the sound of the microphone
    void receive() {
        rx.add_sound(audio.get_heard());
        const std::vector<ReceivedPacket> received = receiver.process(audio.get_heard());

        for (const ReceivedPacket& packet : received) {
            const PacketHeader& header = packet.header;
            if (header.width == 0 || header.height == 0 || header.width > MAX_IMAGE_SIDE || header.height > MAX_IMAGE_SIDE) continue;

            if (header.settings.qam_order != rx_modulation.get_order()) {
                rx_modulation = QAM(header.settings.qam_order);
                rx.points.clear();
            }
            if (rx.image.width != header.width || rx.image.height != header.height) rx.image = Image(header.width, header.height);

            // A few wrong bits change a few pixels, but everything in compressed data
            if (!header.compressed) write_frame(rx.image, header.frame_index, packet.data);
            else if (packet.intact) decompress_frame(rx.image, packet.data);
            rx.add_points(packet.symbols);
            last_header = header;
            quality = packet.quality;
            last_packet = glfwGetTime();
            packets++;
            if (packet.intact) {
                intact_times.push_back(last_packet);
                repaired = packet.repaired;
            } else {
                damaged++;
            }
        }

        while (!intact_times.empty() && glfwGetTime() - intact_times.front() > RATE_TIME) intact_times.pop_front();
        if (!received.empty()) rx.texture.update(rx.image);
    }
};

static void show_tx_controls(App& app) {
    static const unsigned int orders[] = {4, 16, 64, 256, 1024, 4096};
    static const char* order_names[] = {"4-QAM (QPSK)", "16-QAM", "64-QAM", "256-QAM", "1024-QAM", "4096-QAM"};

    // Image
    ImGui::SetNextItemWidth(-130);
    const bool typed = ImGui::InputTextWithHint("##path", "Image path, or drop a file on the window", app.path, sizeof(app.path), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const bool open = ImGui::Button("Open");
    ImGui::SameLine();
    if (ImGui::Button("Test")) {
        app.error.clear();
        app.set_image(test_image());
    }
    if (open && FileDialog::available()) app.dialog.open_image();
    else if (open || typed) app.open_file(app.path);
    if (!app.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4f, 0.4f, 1));
        ImGui::TextWrapped("%s", app.error.c_str());
        ImGui::PopStyleColor();
    }

    ImGui::SetNextItemWidth(150);
    if (ImGui::Combo("Compression", &app.compression, COMPRESSION_NAMES, 4)) app.prepare_frames();
    ImGui::SameLine(248);
    const double size = static_cast<double>(app.frames.size() * FRAME_SIZE);
    ImGui::Text("%.1f kB, %.0f times smaller", size / 1000, std::max(1.0, static_cast<double>(app.tx.image.pixels.size()) / size));

    // Signal
    int order = static_cast<int>(std::find(orders, orders + 6, app.settings.qam_order) - orders);
    int interleaver = static_cast<int>(app.settings.interleaver);
    int fec = static_cast<int>(app.settings.fec);
    bool changed = false;

    ImGui::PushItemWidth(150);
    changed |= ImGui::Combo("Modulation", &order, order_names, 6);
    changed |= ImGui::Combo("Error correction", &fec, FEC_NAMES, 4);
    changed |= ImGui::Combo("Interleaver", &interleaver, INTERLEAVER_NAMES, 3);
    ImGui::SameLine(248);
    changed |= ImGui::Checkbox("Scrambler", &app.settings.scrambler);
    ImGui::PopItemWidth();

    if (changed) {
        app.settings.qam_order = orders[order];
        app.settings.fec = static_cast<FecType>(fec);
        app.settings.interleaver = static_cast<InterleaverType>(interleaver);
        app.refresh_tx();
    }

    app.audio.show_speaker();

    if (ImGui::Button(app.sending ? "Pause" : "Send", ImVec2(60, 0))) {
        if (app.sending) app.sending = false; // the packets already prepared are still played
        else app.start_sending();
    }
    ImGui::SameLine();
    if (ImGui::Button("Restart")) app.position = 0;
    ImGui::SameLine();
    ImGui::Checkbox("Repeat", &app.repeat);
    ImGui::SameLine();
    char text[64];
    std::snprintf(text, sizeof(text), "%.1f kbit/s, %.1f s per image", app.tx_speed(), app.packet_time * static_cast<double>(app.frames.size()));
    ImGui::ProgressBar(static_cast<float>(app.position) / static_cast<float>(app.frames.size()), ImVec2(-1, 0), text);
}

static void show_rx_controls(App& app) {
    app.audio.show_microphone();

    const bool listening = app.audio.is_listening();
    if (ImGui::Button(listening ? "Stop" : "Listen", ImVec2(60, 0))) app.set_listening(!listening);
    ImGui::SameLine();
    if (ImGui::Button("Clear")) app.clear_rx();
    ImGui::SameLine();
    ImGui::BeginDisabled(app.packets == 0);
    if (ImGui::Button("Save")) app.ask_save();
    ImGui::EndDisabled();
    ImGui::SameLine();

    if (!listening) ImGui::TextDisabled("Not listening");
    else if (app.packets > 0 && glfwGetTime() - app.last_packet < 1) ImGui::TextColored(ImVec4(0.4f, 1, 0.4f, 1), "Receiving");
    else ImGui::Text("Waiting for a signal...");

    if (app.packets == 0) return;
    const CoderSettings& settings = app.last_header.settings;
    ImGui::Text("Detected:         %u-QAM, interleaver: %s, scrambler: %s%s", settings.qam_order,
                INTERLEAVER_NAMES[static_cast<int>(settings.interleaver)], settings.scrambler ? "on" : "off",
                app.last_header.compressed ? ", compressed" : "");
    ImGui::Text("Signal quality:   %.1f dB, speed: %.1f kbit/s", app.quality, app.rx_speed());
    ImGui::Text("Packets received: %zu, with errors: %zu (%.1f %%)", app.packets, app.damaged,
                100.0 * static_cast<double>(app.damaged) / static_cast<double>(app.packets));
    if (settings.fec == FecType::None) ImGui::Text("Error correction: None");
    else ImGui::Text("Error correction: %s, %.2f %% of the bits repaired", FEC_NAMES[static_cast<int>(settings.fec)], 100 * app.repaired);
    if (!app.save_message.empty()) {
        ImGui::TextColored(app.save_failed ? ImVec4(1, 0.4f, 0.4f, 1) : ImVec4(0.4f, 1, 0.4f, 1), "%s", app.save_message.c_str());
    }
}

// Image on top, plots below
static void show_side(Side& side, const Modulation& modulation, bool ideal_on_top) {
    side.texture.draw(ImGui::GetContentRegionAvail().y * 0.45f);

    if (ImGui::BeginTabBar("Plots")) {
        if (ImGui::BeginTabItem("Constellation")) {
            draw_constellation(side.points, modulation, ideal_on_top);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Spectrum")) {
            draw_spectrum(side.spectrum, AudioDevice::SAMPLE_RATE / 2000.0f);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Waterfall")) {
            side.waterfall.draw(AudioDevice::SAMPLE_RATE / 2000.0f, static_cast<float>(SPECTRUM_SIZE) / AudioDevice::SAMPLE_RATE);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

static void show_app(App& app) {
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
    const float controls_height = 211;

    ImGui::BeginChild("TX", ImVec2(half, 0), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("TX");
    ImGui::BeginChild("Controls", ImVec2(0, controls_height));
    show_tx_controls(app);
    ImGui::EndChild();
    show_side(app.tx, app.tx_modulation, false);
    ImGui::EndChild();

    ImGui::SameLine();

    ImGui::BeginChild("RX", ImVec2(0, 0), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("RX");
    ImGui::BeginChild("Controls", ImVec2(0, controls_height));
    show_rx_controls(app);
    ImGui::EndChild();
    show_side(app.rx, app.rx_modulation, true);
    ImGui::EndChild();
}

static void on_file_drop(GLFWwindow* window, int count, const char** paths) {
    App* app = static_cast<App*>(glfwGetWindowUserPointer(window));
    if (count > 0) app->open_file(paths[0]);
}

int main(int argc, char** argv) {
    // Window + OpenGL context
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow* window = glfwCreateWindow(1200, 850, "RTTV", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // vsync

    // ImGui setup
    ImGui::CreateContext();
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    { // The textures of the app must be deleted before the window
        App app;
        if (argc > 1) app.open_file(argv[1]);

        glfwSetWindowUserPointer(window, &app);
        glfwSetDropCallback(window, on_file_drop);

        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();
            app.update();

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();

            // One ImGui window that fills the app
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::Begin("RTTV", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
            show_app(app);
            ImGui::End();

            ImGui::Render();
            int w, h;
            glfwGetFramebufferSize(window, &w, &h);
            glViewport(0, 0, w, h);
            glClearColor(0.1f, 0.1f, 0.1f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            glfwSwapBuffers(window);
        }
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
}
