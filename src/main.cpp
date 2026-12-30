#include "image/image_codec.hpp"
#include "link/packet_receiver.hpp"
#include "link/transmitter.hpp"
#include "ofdm/ofdm_receiver.hpp"
#include "signal/spectrum.hpp"
#include "ui/audio_panel.hpp"
#include "ui/file_dialog.hpp"
#include "ui/widgets.hpp"
#include "video/video_link.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <utility>

static const std::size_t FRAME_SIZE = PACKET_DATA_SIZE;
static const std::size_t MAX_IMAGE_SIDE = 256;  // pixels, bigger images are made smaller
static const std::size_t MAX_POINTS = 8000;     // points kept on each constellation
static const std::size_t SPECTRUM_SIZE = 2048;
static const std::size_t PREVIEW_FRAMES = 16;   // shown by TX when nothing is sent
static const double RATE_TIME = 3;              // seconds used to measure the speed of RX, or 3 blocks of OFDM

static const char* WAVEFORM_NAMES[] = {"Single carrier, 15 kHz", "OFDM"}; // same order as Waveform
static const char* INTERLEAVER_NAMES[] = {"None", "Block", "Random"}; // same order as InterleaverType
static const char* FEC_NAMES[FEC_COUNT] = {"None", "Convolutional 3/4", "LDPC 3/4", "LDPC 1/2", "LDPC 1/4",
                                           "LDPC 2/5", "LDPC 2/3", "LDPC 4/5", "LDPC 8/9"}; // same order as FecType
static const char* LDPC_NAMES[] = {"Regular", "Irregular", "Irregular, 4 packets"}; // same order as LdpcType
// In the menu: from the fastest to the strongest
static const FecType FEC_MENU[FEC_COUNT] = {FecType::None, FecType::Ldpc89, FecType::Ldpc45, FecType::Conv34, FecType::Ldpc34,
                                            FecType::Ldpc23, FecType::Ldpc12, FecType::Ldpc25, FecType::Ldpc14};

static const char* TYPE_NAMES[] = {"", ", compressed", ", video"}; // same order as DataType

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
    std::vector<std::future<void>> building; // the error corrections
    AudioPanel audio;
    Side tx;
    Side rx;
    FileDialog dialog;
    std::string error; // of the file
    char path[1024] = "";

    OfdmSettings ofdm;         // of TX and RX

    // TX
    CoderSettings settings{.fec = FecType::Ldpc12}; // works in a room
    QAM tx_modulation{settings.qam_order};
    Transmitter transmitter{Waveform::Ofdm};
    int compression = 2;      // index in COMPRESSION_QUALITIES
    Frames frames;            // the image
    std::string video_file;   // empty when an image is sent
    std::optional<VideoSender> video;
    uint16_t video_index = 0; // number of the next packet
    double next_video_packet = 0;  // time, in seconds
    double packet_length = 0;      // seconds, of the last packet sent
    double block_length = 0;       // seconds, 0 without OFDM
    std::vector<float> tx_sound;   // not shown yet
    double last_update = 0;        // time, in seconds
    std::size_t position = 0; // next frame to send
    bool sending = false;
    bool repeat = true;

    // RX. Everything comes from the microphone, nothing from TX
    // The two waveforms are always searched
    PacketReceiver receiver{SINGLE_CARRIER_CENTER / SOUND_RATE};
    OfdmReceiver ofdm_receiver;
    std::size_t damaged_blocks = 0; // of the OFDM receiver
    double last_damaged = -10;      // time, in seconds
    Waveform last_waveform = Waveform::Ofdm;
    std::optional<VideoReceiver> rx_video;
    std::deque<std::pair<uint16_t, Frame>> video_packets; // received together, given one by one to rx_video
    double next_packet = 0;                               // time, in seconds
    std::string rx_error;
    PacketHeader last_header;
    QAM rx_modulation{4};
    std::size_t packets = 0;
    std::size_t damaged = 0;
    std::size_t second_tries = 0; // packets saved by the second decoding
    float quality = 0;        // dB
    float repaired = 0;       // part of the bits, in the last intact packet
    double last_packet = 0;   // time, in seconds
    std::deque<double> intact_times; // of the last intact packets
    std::string save_message;
    bool save_failed = false;

    App() {
        // Build them now, not in the middle of an image. The longest ones take about a second
        for (FecType type : FEC_MENU) {
            building.push_back(std::async(std::launch::async, [type] {
                for (std::size_t packets : {4, 2, 1}) get_fec(type, LdpcType::Long, packets);
                get_fec(type, LdpcType::Regular);
            }));
        }
        set_image(test_image());
        rx.image = Image(tx.image.width, tx.image.height); // black until something is received
        clear_rx();
    }

    // Called at every refresh
    void update() {
        if (audio.is_playing_signal()) {
            if (video) video->work();
            send_frames();
            show_tx_sound();
            if (!sending) {
                audio.add_signal(transmitter.finish());
                if (audio.signal_finished()) audio.stop_signal();
            }
        } else {
            sending = false; // the speaker was stopped or unplugged
            transmitter.finish();
            tx_sound.clear();
        }
        last_update = glfwGetTime();

        if (const auto file = dialog.file_to_open()) open_file(*file);
        if (const auto file = dialog.file_to_save()) save_received(*file);

        audio.update();
        if (!audio.get_heard().empty()) receive();

        play_video_packets();
        if (rx_video) {
            if (const auto picture = rx_video->next(glfwGetTime())) {
                rx.image = *picture;
                rx.texture.update(rx.image);
            }
        }
    }

    // --- TX ---

    void set_image(const Image& image) {
        tx.image = image;
        video_file.clear();
        video.reset();
        prepare_frames();
    }

    void set_video(const std::string& filename, const Image& first_picture) {
        tx.image = first_picture;
        tx.texture.update(tx.image);
        video_file = filename;
        video.reset();
        if (sending) video.emplace(filename);

        // Only to show a signal before sending
        frames = Frames(PREVIEW_FRAMES, Frame(FRAME_SIZE));
        for (Frame& frame : frames) frame.fill_random();
        refresh_tx();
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

        // A GIF can be both. An image is much faster to try
        const std::string extension = std::filesystem::path(filename).extension().string();
        const bool gif = extension == ".gif" || extension == ".GIF";
        const auto image = load_image(filename, MAX_IMAGE_SIDE);
        error.clear();
        if (image && !(gif && is_video(filename))) {
            set_image(*image);
            return;
        }

        const auto picture = read_first_picture(filename);
        if (picture) set_video(filename, *picture);
        else error = picture.error();
    }

    // Show the signal of the new image or settings, even when nothing is sent
    void refresh_tx() { refresh_tx(transmitter.get_waveform()); }

    void refresh_tx(Waveform waveform) {
        if (sending) {
            // Use the new settings now, not after the sound already prepared
            go_back();
            audio.clear_signal();
        }
        transmitter = Transmitter(waveform, ofdm);
        tx_modulation = QAM(settings.qam_order);
        tx.points.clear();
        tx_sound.clear();
        if (sending) return; // the next packets will be shown

        tx.clear_plots();
        Transmitter preview(waveform, ofdm);
        const std::size_t count = std::min(PREVIEW_FRAMES, frames.size());
        for (std::size_t i = 0; i < count; i++) make_sound(frames[i * frames.size() / count], 0, preview); // from the whole image
        tx.add_sound(tx_sound);
        tx.add_sound(preview.finish());
        tx_sound.clear();
    }

    void set_ofdm(const OfdmSettings& new_settings) {
        ofdm = new_settings;
        ofdm_receiver = OfdmReceiver(ofdm);
        rx.points.clear();
        refresh_tx();
    }

    void start_sending() {
        if (position >= frames.size()) position = 0;
        if (!video_file.empty() && (!video || video->finished())) video.emplace(video_file);
        if (!audio.is_playing_signal()) audio.start_signal();
        sending = audio.is_playing_signal();
        tx.clear_plots();
        if (!sending) refresh_tx();
    }

    // The sound stops immediately. The packets that were not completely heard are sent again later
    void pause() {
        go_back();
        audio.stop_signal();
        sending = false;
    }

    // To the first packet that was not completely heard. OFDM needs the whole block
    void go_back() {
        if (packet_length == 0) return; // nothing was sent
        position -= std::min(position, static_cast<std::size_t>((ready_time() + block_length) / packet_length) + 1);
    }

    // Seconds of sound prepared and not heard yet
    double ready_time() const { return static_cast<double>(audio.signal_waiting()) / SOUND_RATE + transmitter.waiting_time(); }

    void restart() {
        position = 0;
        if (video) video.emplace(video_file);
    }

    // The speaker gives the pace. OFDM needs all the packets of a block before the last one is heard
    void send_frames() {
        const double ahead = transmitter.get_waveform() == Waveform::Ofdm ? ofdm.block_time() + 0.5 : 0;
        auto needed = [&] { return ahead > 0 ? ready_time() < ahead : audio.signal_missing() > 0; };

        if (!video) {
            while (sending && needed()) send_frame();
        } else if (sending && needed() && glfwGetTime() >= next_video_packet) {
            next_video_packet = glfwGetTime() + tx_packet_time() / 3; // ffmpeg needs time to encode
            send_frame();
        }
    }

    // At the speed of the speaker, even when a long sound was prepared
    void show_tx_sound() {
        const double time = std::min(glfwGetTime() - last_update, 0.2);
        const auto count = static_cast<std::ptrdiff_t>(std::min(static_cast<std::size_t>(time * SOUND_RATE), tx_sound.size()));
        tx.add_sound({tx_sound.begin(), tx_sound.begin() + count});
        tx_sound.erase(tx_sound.begin(), tx_sound.begin() + count);
    }

    void send_frame() {
        packet_length = tx_packet_time();
        block_length = transmitter.get_waveform() == Waveform::Ofdm ? ofdm.block_time() : 0;

        if (video) {
            const Frame data = video->next_packet(FRAME_SIZE, tx_speed(), repeat);
            audio.add_signal(make_sound(data, video_index++, transmitter));
            if (const auto picture = video->take_picture()) tx.texture.update(*picture);
            if (video->finished()) sending = false;
            return;
        }

        if (position >= frames.size()) position = 0;
        audio.add_signal(make_sound(frames[position], position, transmitter));

        position++;
        if (position >= frames.size() && !repeat) sending = false;
    }

    // Sound of one frame, empty while OFDM waits for more. It is also kept for the TX plots
    std::vector<float> make_sound(const Frame& data, std::size_t index, Transmitter& output) {
        DataType type = COMPRESSION_QUALITIES[compression] != 0 ? DataType::Compressed : DataType::Pixels;
        if (!video_file.empty()) type = DataType::Video;

        const PacketHeader header = {settings, static_cast<uint16_t>(tx.image.width), static_cast<uint16_t>(tx.image.height),
                                     static_cast<uint16_t>(index), static_cast<uint16_t>(video_file.empty() ? frames.size() : 0), type};
        const std::vector<float> sound = output.send(header, data);

        tx.add_points(make_symbols(settings, {data}));
        tx_sound.insert(tx_sound.end(), sound.begin(), sound.end());
        return sound;
    }

    double tx_speed() const { return link_speed(transmitter.get_waveform(), settings, ofdm); } // kbit/s
    double tx_packet_time() const { return packet_time(transmitter.get_waveform(), settings, ofdm); } // seconds

    // --- RX ---

    void clear_rx() {
        std::fill(rx.image.pixels.begin(), rx.image.pixels.end(), uint8_t{0});
        rx.texture.update(rx.image);
        rx.clear_plots();
        rx_video.reset();
        video_packets.clear();
        rx_error.clear();
        packets = 0;
        damaged = 0;
        second_tries = 0;
        repaired = 0;
        intact_times.clear();
        save_message.clear();
    }

    // Speed really received, only counting the intact packets, in kbit/s
    double rx_speed() const {
        if (intact_times.size() < 2 || glfwGetTime() - intact_times.back() > rx_silence()) return 0;
        const double time = intact_times.back() - intact_times.front();
        // The packets of an OFDM block arrive together: do not count the first ones
        const auto count = intact_times.end() - std::upper_bound(intact_times.begin(), intact_times.end(), intact_times.front());
        return time > 0 ? static_cast<double>(count) * FRAME_SIZE * 8 / time / 1000 : 0;
    }

    // Seconds without packets that are normal
    double rx_silence() const { return last_waveform == Waveform::Ofdm ? ofdm.block_time() + 1 : 1; }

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
            receiver = PacketReceiver(SINGLE_CARRIER_CENTER / SOUND_RATE);
            ofdm_receiver = OfdmReceiver(ofdm);
            clear_rx();
        }
    }

    void receive_image(const ReceivedPacket& packet) {
        const PacketHeader& header = packet.header;
        rx_video.reset();
        video_packets.clear();
        if (rx.image.width != header.width || rx.image.height != header.height) rx.image = Image(header.width, header.height);

        // A few wrong bits change a few pixels, but everything in compressed data
        if (header.type == DataType::Pixels) write_frame(rx.image, header.frame_index, packet.data);
        else if (packet.intact) decompress_frame(rx.image, packet.data);
    }

    // The packets of an OFDM block arrive together: give them to the video at a regular speed
    void play_video_packets() {
        const double now = glfwGetTime();
        const double time = packet_time(last_waveform, last_header.settings, ofdm);
        while (!video_packets.empty() && now >= next_packet) {
            const auto [index, data] = video_packets.front();
            video_packets.pop_front();
            receive_video(index, data);

            // A bit faster when more than one block is waiting
            const bool late = static_cast<double>(video_packets.size()) * time > rx_silence() + 0.5;
            next_packet = std::max(next_packet, now - 0.2) + time * (late ? 0.8 : 1);
        }
    }

    void receive_video(uint16_t index, const Frame& data) {
        if (!rx_error.empty()) return;
        if (!rx_video) rx_video.emplace();
        rx_video->set_rate(video_rate(link_speed(last_waveform, last_header.settings, ofdm)));
        try {
            rx_video->add(index, data);
        } catch (const std::runtime_error& problem) {
            rx_error = problem.what(); // ffmpeg is not installed
        }
    }

    // Decode the sound of the microphone
    void receive() {
        rx.add_sound(audio.get_heard());
        receive(receiver.process(audio.get_heard()), Waveform::SingleCarrier);
        const std::vector<ReceivedPacket> packets_found = ofdm_receiver.process(audio.get_heard());
        rx.add_points(IQ(ofdm_receiver.get_live_values())); // do not wait for the end of the block
        receive(packets_found, Waveform::Ofdm);
        if (ofdm_receiver.get_damaged_count() > damaged_blocks) last_damaged = glfwGetTime();
        damaged_blocks = ofdm_receiver.get_damaged_count();

        while (!intact_times.empty() && glfwGetTime() - intact_times.front() > std::max(RATE_TIME, 3 * rx_silence())) intact_times.pop_front();
    }

    void receive(const std::vector<ReceivedPacket>& received, Waveform waveform) {
        const double now = glfwGetTime(); // the same for all: see rx_speed()
        bool show_points = waveform == Waveform::SingleCarrier; // OFDM: already shown, see receive()
        for (const ReceivedPacket& packet : received) {
            const PacketHeader& header = packet.header;
            if (header.width == 0 || header.height == 0 || header.width > MAX_IMAGE_SIDE || header.height > MAX_IMAGE_SIDE) continue;

            if (header.settings.qam_order != rx_modulation.get_order()) {
                rx_modulation = QAM(header.settings.qam_order);
                rx.points.clear();
                show_points = true;
            }
            last_header = header;
            last_waveform = waveform;
            if (header.type == DataType::Video) {
                if (packet.intact) video_packets.push_back({header.frame_index, packet.data});
            } else {
                receive_image(packet);
            }
            if (show_points) rx.add_points(packet.symbols);
            quality = packet.quality;
            last_packet = now;
            packets++;
            second_tries += packet.second_try;
            if (packet.intact) {
                intact_times.push_back(last_packet);
                repaired = packet.repaired;
            } else {
                damaged++;
            }
        }

        if (!received.empty()) rx.texture.update(rx.image);
    }
};

static void show_tx_controls(App& app) {
    static const unsigned int orders[] = {4, 16, 64, 256, 1024, 4096};
    static const char* order_names[] = {"4-QAM (QPSK)", "16-QAM", "64-QAM", "256-QAM", "1024-QAM", "4096-QAM"};

    // Image
    ImGui::SetNextItemWidth(-130);
    const bool typed = ImGui::InputTextWithHint("##path", "Image or video path, or drop a file on the window", app.path, sizeof(app.path), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    const bool open = ImGui::Button("Open");
    ImGui::SameLine();
    if (ImGui::Button("Test")) {
        app.error.clear();
        app.set_image(test_image());
    }
    if (open && FileDialog::available()) app.dialog.open_file();
    else if (open || typed) app.open_file(app.path);
    if (!app.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4f, 0.4f, 1));
        ImGui::TextWrapped("%s", app.error.c_str());
        ImGui::PopStyleColor();
    }

    const bool is_video = !app.video_file.empty();
    ImGui::BeginDisabled(is_video);
    ImGui::SetNextItemWidth(150);
    if (ImGui::Combo("Compression", &app.compression, COMPRESSION_NAMES, 4)) app.prepare_frames();
    ImGui::EndDisabled();
    ImGui::SameLine(248);
    const double size = static_cast<double>(app.frames.size() * FRAME_SIZE);
    if (is_video) ImGui::Text("AV1 video, %zu x %zu, %d pictures/s", VIDEO_WIDTH, VIDEO_HEIGHT, video_rate(app.tx_speed()));
    else ImGui::Text("%.1f kB, %.0f times smaller", size / 1000, std::max(1.0, static_cast<double>(app.tx.image.pixels.size()) / size));

    // Signal
    int order = static_cast<int>(std::find(orders, orders + 6, app.settings.qam_order) - orders);
    int interleaver = static_cast<int>(app.settings.interleaver);
    bool changed = false;

    ImGui::PushItemWidth(150);
    changed |= ImGui::Combo("Modulation", &order, order_names, 6);
    ImGui::SameLine(248);
    int waveform = static_cast<int>(app.transmitter.get_waveform());
    ImGui::SetNextItemWidth(200);
    const bool new_waveform = ImGui::Combo("Waveform", &waveform, WAVEFORM_NAMES, 2);
    if (ImGui::BeginCombo("Error correction", FEC_NAMES[static_cast<int>(app.settings.fec)], ImGuiComboFlags_HeightLargest)) {
        for (FecType type : FEC_MENU) {
            if (ImGui::Selectable(FEC_NAMES[static_cast<int>(type)], type == app.settings.fec)) {
                app.settings.fec = type;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine(280);
    int ldpc = static_cast<int>(app.settings.ldpc);
    ImGui::SetNextItemWidth(168);
    ImGui::BeginDisabled(app.settings.fec == FecType::None || app.settings.fec == FecType::Conv34);
    if (ImGui::Combo("LDPC type", &ldpc, LDPC_NAMES, 3)) {
        app.settings.ldpc = static_cast<LdpcType>(ldpc);
        changed = true;
    }
    ImGui::EndDisabled();
    changed |= ImGui::Combo("Interleaver", &interleaver, INTERLEAVER_NAMES, 3);
    ImGui::SameLine(248);
    changed |= ImGui::Checkbox("Scrambler", &app.settings.scrambler);
    ImGui::PopItemWidth();

    if (changed) {
        app.settings.qam_order = orders[order];
        app.settings.interleaver = static_cast<InterleaverType>(interleaver);
        app.refresh_tx();
    }
    if (new_waveform) app.refresh_tx(static_cast<Waveform>(waveform));

    app.audio.show_speaker();

    if (ImGui::Button(app.sending ? "Pause" : "Send", ImVec2(60, 0))) {
        if (app.sending) app.pause();
        else app.start_sending();
    }
    ImGui::SameLine();
    if (ImGui::Button("Restart")) app.restart();
    ImGui::SameLine();
    ImGui::Checkbox("Repeat", &app.repeat);
    ImGui::SameLine();
    char text[64];
    if (is_video) {
        ImGui::Text("%.1f kbit/s, %.0f s sent", app.tx_speed(), app.video ? app.video->get_time() : 0.0);
        return;
    }
    std::snprintf(text, sizeof(text), "%.1f kbit/s, %.1f s per image", app.tx_speed(), app.tx_packet_time() * static_cast<double>(app.frames.size()));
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
    else if (app.ofdm_receiver.is_receiving() || (app.packets > 0 && glfwGetTime() - app.last_packet < 1)) ImGui::TextColored(ImVec4(0.4f, 1, 0.4f, 1), "Receiving");
    else if (glfwGetTime() - app.last_damaged < 5) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "OFDM found but too damaged, see Channel");
    else ImGui::Text("Waiting for a signal...");

    if (app.packets == 0) return;
    const CoderSettings& settings = app.last_header.settings;
    ImGui::Text("Detected:         %s, %u-QAM%s", app.last_waveform == Waveform::Ofdm ? "OFDM" : "Single carrier",
                settings.qam_order, TYPE_NAMES[static_cast<int>(app.last_header.type)]);
    ImGui::Text("Interleaver:      %s, scrambler: %s", INTERLEAVER_NAMES[static_cast<int>(settings.interleaver)], settings.scrambler ? "on" : "off");
    ImGui::Text("Signal quality:   %.1f dB, speed: %.1f kbit/s", app.quality, app.rx_speed());
    ImGui::Text("Packets received: %zu, with errors: %zu (%.1f %%), saved by a second try: %zu", app.packets, app.damaged,
                100.0 * static_cast<double>(app.damaged) / static_cast<double>(app.packets), app.second_tries);
    if (settings.fec == FecType::None) ImGui::Text("Error correction: None");
    else if (settings.fec == FecType::Conv34) ImGui::Text("Error correction: %s, %.2f %% of the bits repaired", FEC_NAMES[1], 100 * app.repaired);
    else ImGui::Text("Error correction: %s %s, %.2f %% of the bits repaired", FEC_NAMES[static_cast<int>(settings.fec)],
                     LDPC_NAMES[static_cast<int>(settings.ldpc)], 100 * app.repaired);
    if (!app.rx_error.empty()) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", app.rx_error.c_str());
    if (!app.save_message.empty()) {
        ImGui::TextColored(app.save_failed ? ImVec4(1, 0.4f, 0.4f, 1) : ImVec4(0.4f, 1, 0.4f, 1), "%s", app.save_message.c_str());
    }
}

// Used by TX and RX. The changes are applied when the mouse button is released
static void show_ofdm_controls(App& app) {
    static const char* spacings[] = {"47 Hz", "23 Hz", "12 Hz", "6 Hz", "3 Hz", "1.5 Hz"}; // FFT of 128 to 4096
    static OfdmSettings edited;
    bool done = false;

    ImGui::AlignTextToFramePadding();
    ImGui::Text("OFDM, same on both computers:");
    ImGui::PushItemWidth(120);

    ImGui::SameLine();
    float center = static_cast<float>(edited.center);
    if (ImGui::SliderFloat("Center", &center, 600, 18000, "%.0f Hz", ImGuiSliderFlags_Logarithmic)) edited.center = std::round(center / 50) * 50;
    done |= ImGui::IsItemDeactivatedAfterEdit();

    ImGui::SameLine();
    int carriers = static_cast<int>(edited.carriers);
    if (ImGui::SliderInt("Carriers", &carriers, 16, static_cast<int>(edited.max_carriers()))) edited.carriers = static_cast<std::size_t>(std::max(carriers, 0));
    done |= ImGui::IsItemDeactivatedAfterEdit();

    ImGui::SameLine();
    int pilots = static_cast<int>(edited.pilots);
    if (ImGui::SliderInt("Pilots", &pilots, 4, static_cast<int>(edited.carriers / 3))) edited.pilots = static_cast<std::size_t>(std::max(pilots, 0));
    done |= ImGui::IsItemDeactivatedAfterEdit();

    ImGui::SameLine();
    ImGui::SetNextItemWidth(70);
    int spacing = std::countr_zero(edited.fft_size) - 7;
    if (ImGui::Combo("Spacing", &spacing, spacings, 6)) {
        // Keep the same bandwidth
        const std::size_t size = std::size_t{128} << spacing;
        edited.carriers = edited.carriers * size / edited.fft_size;
        edited.pilots = edited.pilots * size / edited.fft_size;
        edited.fft_size = size;
        done = true;
    }
    ImGui::PopItemWidth();

    const OfdmSettings valid = edited.limited();
    ImGui::SameLine();
    ImGui::Text("%.0f to %.0f Hz", valid.center - valid.bandwidth() / 2, valid.center + valid.bandwidth() / 2);

    if (done) {
        edited = valid;
        if (edited != app.ofdm) app.set_ofdm(edited);
    }
}

// Image on top, plots below. Only RX has a channel
static void show_side(Side& side, const Modulation& modulation, bool ideal_on_top, const App* channel = nullptr) {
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
        if (channel && ImGui::BeginTabItem("Channel")) {
            const OfdmSettings& ofdm = channel->ofdm;
            draw_channel(channel->ofdm_receiver.get_levels(), channel->ofdm_receiver.get_noise(),
                         ofdm.center - ofdm.bandwidth() / 2, ofdm.center + ofdm.bandwidth() / 2);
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
    show_ofdm_controls(app);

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
    show_side(app.rx, app.rx_modulation, true, &app);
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
