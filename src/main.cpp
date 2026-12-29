#include "image/image.hpp"
#include "link/link.hpp"
#include "signal/spectrum.hpp"
#include "ui/widgets.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cstdio>
#include <deque>
#include <string>

static const std::size_t FRAME_SIZE = 192;      // bytes, a multiple of 3 for 4096-QAM
static const std::size_t MAX_IMAGE_SIDE = 256;  // pixels, bigger images are made smaller
static const std::size_t MAX_POINTS = 8000;     // points kept on each constellation
static const std::size_t SPECTRUM_SIZE = 512;

// What one side (TX or RX) shows
struct Side {
    Image image;
    Texture texture;
    std::deque<std::complex<float>> points;
    std::vector<float> spectrum;

    void clear_signal() {
        points.clear();
        spectrum.clear();
    }

    void add_signal(const IQ& symbols, const IQ& samples) {
        for (std::size_t i = 0; i < symbols.getsize(); i++) points.push_back(symbols.get_iq(i));
        while (points.size() > MAX_POINTS) points.pop_front();

        // Average with the previous ones, or the curve moves too much to be read
        const std::vector<float> latest = power_spectrum(samples, SPECTRUM_SIZE);
        if (spectrum.empty()) spectrum = latest;
        for (std::size_t i = 0; i < spectrum.size(); i++) spectrum[i] = 0.9f * spectrum[i] + 0.1f * latest[i];
    }
};

struct App {
    LinkSettings settings;
    Link link{settings};
    Side tx;
    Side rx;

    Frames frames;            // the TX image
    std::size_t position = 0; // next frame to send
    bool sending = true;
    bool repeat = true;
    int speed = 8;            // frames sent per screen refresh

    std::size_t total_bits = 0;
    std::size_t total_errors = 0;

    char path[1024] = "";
    std::string error;

    void set_image(const Image& image) {
        tx.image = image;
        tx.texture.update(tx.image);
        frames = image_to_frames(tx.image, FRAME_SIZE);
        restart();
    }

    void open_file(const std::string& filename) {
        std::snprintf(path, sizeof(path), "%s", filename.c_str());

        auto image = load_image(filename, MAX_IMAGE_SIDE);
        error = image ? "" : image.error();
        if (image) set_image(*image);
    }

    // Send the image again from the top, to an empty RX image
    void restart() {
        rx.image = Image(tx.image.width, tx.image.height);
        rx.texture.update(rx.image);
        position = 0;
        sending = true;
        clear_results();
    }

    void clear_results() {
        tx.clear_signal();
        rx.clear_signal();
        total_bits = 0;
        total_errors = 0;
    }

    // The image continues with the new settings
    void apply_settings() {
        link = Link(settings);
        clear_results();
    }

    // Send the next part of the image
    void send() {
        if (position >= frames.size()) position = 0;
        const std::size_t count = std::min(static_cast<std::size_t>(speed), frames.size() - position);
        const auto first = frames.begin() + static_cast<std::ptrdiff_t>(position);

        const LinkResult result = link.run(Frames(first, first + static_cast<std::ptrdiff_t>(count)));

        for (std::size_t i = 0; i < count; i++) write_frame(rx.image, position + i, result.decoded[i]);
        rx.texture.update(rx.image);

        tx.add_signal(result.tx_symbols, result.tx_samples);
        rx.add_signal(result.rx_symbols, result.rx_samples);
        total_bits += count * FRAME_SIZE * 8;
        total_errors += result.bit_errors;

        position += count;
        if (position >= frames.size() && !repeat) sending = false;
    }
};

static void show_tx_controls(App& app) {
    static const unsigned int orders[] = {4, 16, 64, 256, 1024, 4096};
    static const char* order_names[] = {"4-QAM (QPSK)", "16-QAM", "64-QAM", "256-QAM", "1024-QAM", "4096-QAM"};
    static const char* interleaver_names[] = {"None", "Block", "Random"}; // same order as InterleaverType

    ImGui::SetNextItemWidth(-130);
    bool open = ImGui::InputTextWithHint("##path", "Image path, or drop a file on the window", app.path, sizeof(app.path), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    open |= ImGui::Button("Open");
    ImGui::SameLine();
    if (ImGui::Button("Test")) {
        app.error.clear();
        app.set_image(test_image());
    }
    if (open) app.open_file(app.path);
    if (!app.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 0.4f, 0.4f, 1));
        ImGui::TextWrapped("%s", app.error.c_str());
        ImGui::PopStyleColor();
    }

    int order = static_cast<int>(std::find(orders, orders + 6, app.settings.qam_order) - orders);
    int interleaver = static_cast<int>(app.settings.interleaver);
    bool changed = false;

    ImGui::PushItemWidth(150);
    changed |= ImGui::Combo("Modulation", &order, order_names, 6);
    changed |= ImGui::Combo("Interleaver", &interleaver, interleaver_names, 3);
    ImGui::SameLine();
    changed |= ImGui::Checkbox("Scrambler", &app.settings.scrambler);
    ImGui::SliderInt("Speed", &app.speed, 1, 16, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopItemWidth();

    if (changed) {
        app.settings.qam_order = orders[order];
        app.settings.interleaver = static_cast<InterleaverType>(interleaver);
        app.apply_settings();
    }

    if (ImGui::Button(app.sending ? "Pause" : "Send", ImVec2(60, 0))) app.sending = !app.sending;
    ImGui::SameLine();
    if (ImGui::Button("Restart")) app.restart();
    ImGui::SameLine();
    ImGui::Checkbox("Repeat", &app.repeat);
    ImGui::SameLine();
    ImGui::ProgressBar(static_cast<float>(app.position) / static_cast<float>(app.frames.size()));
}

static void show_rx_controls(App& app) {
    ImGui::SetNextItemWidth(250);
    if (ImGui::SliderFloat("SNR", &app.settings.snr_db, 0.0f, 50.0f, "%.1f dB", ImGuiSliderFlags_AlwaysClamp)) {
        app.apply_settings();
    }

    ImGui::Text("Bits received: %zu", app.total_bits);
    ImGui::Text("Wrong bits:    %zu", app.total_errors);
    ImGui::Text("Error rate:    %.2e", static_cast<double>(app.total_errors) / static_cast<double>(std::max<std::size_t>(app.total_bits, 1)));
}

// Image on top, constellation or spectrum below
static void show_side(const Side& side, const Modulation& modulation, bool ideal_on_top) {
    side.texture.draw(ImGui::GetContentRegionAvail().y * 0.45f);

    if (ImGui::BeginTabBar("Plots")) {
        if (ImGui::BeginTabItem("Constellation")) {
            draw_constellation(side.points, modulation, ideal_on_top);
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Spectrum")) {
            draw_spectrum(side.spectrum);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
}

static void show_app(App& app) {
    const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) / 2;
    const float controls_height = 160;

    ImGui::BeginChild("TX", ImVec2(half, 0), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("TX");
    ImGui::BeginChild("Controls", ImVec2(0, controls_height));
    show_tx_controls(app);
    ImGui::EndChild();
    show_side(app.tx, app.link.get_modulation(), false);
    ImGui::EndChild();

    ImGui::SameLine();

    ImGui::BeginChild("RX", ImVec2(0, 0), ImGuiChildFlags_Borders);
    ImGui::SeparatorText("RX");
    ImGui::BeginChild("Controls", ImVec2(0, controls_height));
    show_rx_controls(app);
    ImGui::EndChild();
    show_side(app.rx, app.link.get_modulation(), true);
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
        app.set_image(test_image());
        if (argc > 1) app.open_file(argv[1]);

        glfwSetWindowUserPointer(window, &app);
        glfwSetDropCallback(window, on_file_drop);

        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();
            if (app.sending) app.send();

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
