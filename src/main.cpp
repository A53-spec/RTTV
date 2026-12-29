#include "link/link.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <deque>

static const std::size_t FRAME_COUNT = 4;
static const std::size_t FRAME_SIZE = 192;  // bytes, a multiple of 3 for 4096-QAM
static const std::size_t MAX_POINTS = 8000; // points kept on the constellation

// Everything the interface shows
struct App {
    LinkSettings settings;
    Link link{settings};
    bool running = true;

    std::deque<std::complex<float>> points;
    Frames sent;
    Frames received;
    std::size_t total_bits = 0;
    std::size_t total_errors = 0;

    // Use the new settings and forget the old results
    void restart() {
        link = Link(settings);
        points.clear();
        total_bits = 0;
        total_errors = 0;
    }

    // Send random frames and receive them
    void send() {
        sent.assign(FRAME_COUNT, Frame(FRAME_SIZE));
        for (Frame& frame : sent) frame.fill_random();

        LinkResult result = link.run(sent);
        received = result.decoded;
        total_bits += FRAME_COUNT * FRAME_SIZE * 8;
        total_errors += result.bit_errors;

        for (std::size_t i = 0; i < result.received.getsize(); i++) points.push_back(result.received.get_iq(i));
        while (points.size() > MAX_POINTS) points.pop_front();
    }
};

// First bytes of a frame. Wrong ones are red
static void show_bytes(const char* label, const Frame& frame, const Frame& reference) {
    ImGui::Text("%s", label);
    for (std::size_t i = 0; i < 8; i++) {
        ImGui::SameLine(80.0f + 24.0f * static_cast<float>(i));
        ImVec4 color = frame[i] == reference[i] ? ImVec4(1, 1, 1, 1) : ImVec4(1, 0.3f, 0.3f, 1);
        ImGui::TextColored(color, "%02X", frame[i]);
    }
}

static void show_controls(App& app) {
    static const unsigned int orders[] = {4, 16, 64, 256, 1024, 4096};
    static const char* order_names[] = {"4-QAM (QPSK)", "16-QAM", "64-QAM", "256-QAM", "1024-QAM", "4096-QAM"};
    static const char* interleaver_names[] = {"None", "Block", "Random"}; // same order as InterleaverType

    int order = static_cast<int>(std::find(orders, orders + 6, app.settings.qam_order) - orders);
    int interleaver = static_cast<int>(app.settings.interleaver);
    bool changed = false;

    ImGui::PushItemWidth(150);
    changed |= ImGui::Combo("Modulation", &order, order_names, 6);
    changed |= ImGui::Combo("Interleaver", &interleaver, interleaver_names, 3);
    changed |= ImGui::Checkbox("Scrambler", &app.settings.scrambler);
    changed |= ImGui::SliderFloat("SNR", &app.settings.snr_db, 0.0f, 50.0f, "%.1f dB", ImGuiSliderFlags_AlwaysClamp);
    ImGui::PopItemWidth();

    if (changed) {
        app.settings.qam_order = orders[order];
        app.settings.interleaver = static_cast<InterleaverType>(interleaver);
        app.restart();
    }

    ImGui::Separator();
    ImGui::Checkbox("Send continuously", &app.running);
    ImGui::BeginDisabled(app.running);
    bool send_once = ImGui::Button("Send once");
    ImGui::EndDisabled();

    if (changed || app.running || send_once) app.send();

    ImGui::Separator();
    ImGui::Text("Bits sent:   %zu", app.total_bits);
    ImGui::Text("Wrong bits:  %zu", app.total_errors);
    ImGui::Text("Error rate:  %.2e", static_cast<double>(app.total_errors) / static_cast<double>(std::max<std::size_t>(app.total_bits, 1)));

    ImGui::Separator();
    ImGui::Text("First bytes of the last data");
    show_bytes("Sent", app.sent[0], app.sent[0]);
    show_bytes("Received", app.received[0], app.sent[0]);
}

static void show_constellation(const App& app) {
    const float range = 1.6f; // I and Q go from -range to +range

    // Largest square that fits, centered
    ImVec2 space = ImGui::GetContentRegionAvail();
    ImVec2 corner = ImGui::GetCursorScreenPos();
    float size = std::max(std::min(space.x, space.y), 1.0f);
    ImVec2 min(corner.x + (space.x - size) / 2, corner.y + (space.y - size) / 2);
    ImVec2 max(min.x + size, min.y + size);
    ImVec2 center(min.x + size / 2, min.y + size / 2);
    float scale = size / (2 * range);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(min, max, true);
    draw->AddRectFilled(min, max, IM_COL32(15, 15, 20, 255));
    draw->AddLine(ImVec2(min.x, center.y), ImVec2(max.x, center.y), IM_COL32(80, 80, 80, 255));
    draw->AddLine(ImVec2(center.x, min.y), ImVec2(center.x, max.y), IM_COL32(80, 80, 80, 255));

    // On screen y goes down, so Q is flipped
    auto draw_point = [&](std::complex<float> iq, float radius, ImU32 color) {
        float x = center.x + iq.real() * scale;
        float y = center.y - iq.imag() * scale;
        draw->AddRectFilled(ImVec2(x - radius, y - radius), ImVec2(x + radius, y + radius), color);
    };

    for (std::complex<float> point : app.points) draw_point(point, 1.0f, IM_COL32(80, 200, 255, 160));

    // Ideal points: a square grid, up to the point closest to the top right corner
    const Modulation& modulation = app.link.get_modulation();
    int levels = static_cast<int>(std::lround(std::sqrt(modulation.get_order())));
    float outer = modulation.nearest({10, 10}).real();
    float step = 2 * outer / static_cast<float>(levels - 1);
    float radius = levels > 16 ? 0.5f : 2.0f;

    for (int i = 0; i < levels; i++) {
        for (int j = 0; j < levels; j++) {
            std::complex<float> ideal(step * static_cast<float>(i) - outer, step * static_cast<float>(j) - outer);
            draw_point(ideal, radius, IM_COL32(255, 90, 90, 255));
        }
    }

    draw->AddText(ImVec2(max.x - 14, center.y + 4), IM_COL32(180, 180, 180, 255), "I");
    draw->AddText(ImVec2(center.x + 6, min.y + 4), IM_COL32(180, 180, 180, 255), "Q");
    draw->PopClipRect();
}

int main() {
    // Window + OpenGL context
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow* window = glfwCreateWindow(1000, 700, "RTTV", nullptr, nullptr);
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

    App app;
    app.send();

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // One ImGui window that fills the app: controls on the left, constellation on the right
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("RTTV", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);

        ImGui::BeginChild("Controls", ImVec2(290, 0));
        show_controls(app);
        ImGui::EndChild();

        ImGui::SameLine();
        ImGui::BeginChild("Constellation");
        show_constellation(app);
        ImGui::EndChild();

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

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
}
