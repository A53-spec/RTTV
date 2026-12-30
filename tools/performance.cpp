#include "performance/simulation.hpp"

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

// Draws how many errors are left with each mode, against the noise

static const unsigned int ORDERS[] = {4, 16, 64, 256, 1024, 4096};
static const char* ORDER_NAMES[] = {"4-QAM (QPSK)", "16-QAM", "64-QAM", "256-QAM", "1024-QAM", "4096-QAM"};

// From the fastest to the strongest
static const FecType FECS[] = {FecType::None, FecType::Conv34, FecType::Ldpc89, FecType::Ldpc45, FecType::Ldpc34,
                               FecType::Ldpc23, FecType::Ldpc12, FecType::Ldpc25, FecType::Ldpc14};
static const char* FEC_NAMES[] = {"No correction", "Convolutional 3/4", "LDPC 8/9", "LDPC 4/5", "LDPC 3/4",
                                  "LDPC 2/3", "LDPC 1/2", "LDPC 2/5", "LDPC 1/4"};
static const int FIRST_LDPC = 2; // in FECS

static const char* TYPE_NAMES[] = {"Regular", "Irregular", "Irregular, 4 packets"}; // same order as LdpcType

static const char* PRECISION_NAMES[] = {"Quick", "Normal", "Slow"};
static const uint64_t PRECISIONS[] = {2000, 20000, 200000}; // packets for each point

// Very low rates: blocks are much longer, so there are fewer of them
static const char* BLOCK_NAMES[] = {"200 000 bits", "1 000 000 bits"};
static const std::size_t BLOCKS[] = {200000, 1000000};
static const uint64_t LOW_RATE_PRECISIONS[] = {50, 200, 1000};

static const uint64_t MIN_ERRORS = 5; // with fewer bad packets, the point is only luck: not drawn

// Easy to tell apart, also for color-blind people. Gray is for no correction
static const ImU32 COLORS[] = {IM_COL32(57, 135, 229, 255), IM_COL32(217, 89, 38, 255), IM_COL32(25, 158, 112, 255), IM_COL32(201, 133, 0, 255),
                               IM_COL32(213, 81, 129, 255), IM_COL32(0, 131, 0, 255), IM_COL32(144, 133, 233, 255), IM_COL32(230, 103, 103, 255)};
static const ImU32 NEUTRAL = IM_COL32(150, 150, 150, 255);
static const ImU32 BACKGROUND = IM_COL32(15, 15, 20, 255);
static const ImU32 GRID = IM_COL32(50, 50, 55, 255);
static const ImU32 LABEL = IM_COL32(180, 180, 180, 255);

struct Series {
    std::string name;
    ImU32 color;
    std::function<Mode()> mode; // building the code takes some time
};

static ImU32 fade(ImU32 color, int alpha) {
    return (color & ~IM_COL32_A_MASK) | static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT;
}

struct App {
    enum class Compare { Corrections, Types, Modulations, LowRates };

    int compare = 0;
    int order = 1;
    int fec = 6;       // in FECS
    int ldpc = 1;
    int precision = 1;
    int block = 0;     // in BLOCKS

    std::vector<Series> series; // same order as curves
    std::vector<Curve> curves;
    std::unique_ptr<Simulation> simulation;
    std::future<std::unique_ptr<Simulation>> starting; // building the codes takes some time
    bool restart = false;
    int highlighted = -1;       // line of the table under the mouse
    double cursor = NAN;        // Eb/N0 under the mouse, shown on both graphs
    std::string message;

    App() { start(); }

    void start() {
        // The previous one can still be starting: it cannot be stopped before
        if (starting.valid()) {
            restart = true;
            return;
        }
        restart = false;
        series.clear();
        curves.clear();
        message.clear();

        auto settings = [&](int new_order, int new_fec, int new_ldpc) {
            const CoderSettings all = {ORDERS[new_order], InterleaverType::None, true, FECS[new_fec], static_cast<LdpcType>(new_ldpc)};
            return [all, packets = PRECISIONS[precision]] { return link_mode(all, packets); };
        };
        switch (static_cast<Compare>(compare)) {
            case Compare::Corrections:
                for (int i = 0; i < IM_ARRAYSIZE(FECS); i++) series.push_back({FEC_NAMES[i], i == 0 ? NEUTRAL : COLORS[i - 1], settings(order, i, ldpc)});
                break;
            case Compare::Types:
                series.push_back({FEC_NAMES[0], NEUTRAL, settings(order, 0, 0)});
                for (int i = 0; i < 3; i++) series.push_back({TYPE_NAMES[i], COLORS[i], settings(order, fec, i)});
                break;
            case Compare::Modulations:
                for (int i = 0; i < IM_ARRAYSIZE(ORDERS); i++) series.push_back({ORDER_NAMES[i], COLORS[i], settings(i, fec, ldpc)});
                break;
            case Compare::LowRates: {
                auto low_rate = [&](const Protograph& protograph, std::size_t rate) {
                    return [&protograph, copies = BLOCKS[block] / rate, packets = LOW_RATE_PRECISIONS[precision]] { return low_rate_mode(protograph, copies, packets); };
                };
                series.push_back({"LDPC 1/50", COLORS[0], low_rate(PROTOGRAPH_1_50, 50)});
                series.push_back({"LDPC 1/100", COLORS[1], low_rate(PROTOGRAPH_1_100, 100)});
                break;
            }
        }

        // The previous one is also stopped there: it finishes its packets first
        starting = std::async(std::launch::async, [all = series, previous = std::move(simulation)]() mutable {
            previous.reset();
            std::vector<Mode> modes;
            for (const Series& each : all) modes.push_back(each.mode());
            return std::make_unique<Simulation>(modes);
        });
    }

    // Called at every refresh
    void update() {
        if (starting.valid() && starting.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            simulation = starting.get();
            if (restart) start();
        }
        if (simulation) curves = simulation->get_curves();
    }

    void save() {
        const char* name = "performance.csv";
        std::FILE* file = std::fopen(name, "w");
        if (!file) {
            message = "Cannot write performance.csv";
            return;
        }
        std::fprintf(file, "mode,qam,eb_n0_db,ber,fer,packets,bad_packets,shannon_limit_db,qam_limit_db\n");
        for (std::size_t i = 0; i < curves.size(); i++) {
            for (const Curve::Point& point : curves[i].points) {
                if (point.errors.packets == 0) continue;
                std::fprintf(file, "\"%s\",%u,%.2f,%.3e,%.3e,%llu,%llu,%.2f,%.2f\n", series[i].name.c_str(), curves[i].mode.qam_order, point.eb_n0,
                             point.errors.ber(), point.errors.fer(), static_cast<unsigned long long>(point.errors.packets),
                             static_cast<unsigned long long>(point.errors.bad_packets), curves[i].shannon, curves[i].limit);
            }
        }
        const bool right = std::fclose(file) == 0;
        message = right ? "Saved in performance.csv" : "Cannot write performance.csv";
    }
};

using Rate = std::function<double(const ErrorCount&)>;

// Points that are sure enough to be drawn
static std::vector<const Curve::Point*> visible_points(const Curve& curve) {
    std::vector<const Curve::Point*> points;
    for (const Curve::Point& point : curve.points) {
        if (point.errors.bad_packets < MIN_ERRORS) break;
        points.push_back(&point);
    }
    return points;
}

// Between two vertical lines, in dB
static double grid_step(double low, double high) {
    for (double step : {0.1, 0.2, 0.5, 1.0, 2.0}) {
        if (high - low <= 12 * step) return step;
    }
    return 4;
}

// All the curves need the same scale to be compared
static std::pair<double, double> find_range(const App& app) {
    double low = INFINITY;
    double high = -INFINITY;
    for (const Curve& curve : app.curves) {
        low = std::min(low, std::isfinite(curve.limit) ? curve.limit : curve.shannon);
        high = std::max(high, (std::isfinite(curve.limit) ? curve.limit : curve.shannon) + 8 * curve.mode.step);
        for (const Curve::Point* point : visible_points(curve)) high = std::max(high, point->eb_n0);
    }
    if (!std::isfinite(low)) return {0, 10};
    const double step = grid_step(low, high);
    return {std::floor(low / step - 0.3) * step, std::ceil(high / step + 0.3) * step};
}

// Errors on a log scale, from 1 to lowest. Nothing is hidden: the table has the same information
static void draw_errors(App& app, const char* title, const Rate& rate, int decades, ImVec2 size, bool& hovered) {
    ImGui::BeginChild(title, size);
    ImGui::TextUnformatted(title);

    const ImVec2 corner = ImGui::GetCursorScreenPos();
    const ImVec2 space = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("graph", ImVec2(std::max(space.x, 1.0f), std::max(space.y, 1.0f)));
    const ImVec2 min(corner.x + 46, corner.y + 4);
    const ImVec2 max(corner.x + std::max(space.x - 16, 60.0f), corner.y + std::max(space.y - 36, 20.0f));
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(min, max, BACKGROUND);

    const auto [low, high] = find_range(app);
    auto x_of = [&, low = low, high = high](double db) { return min.x + static_cast<float>((db - low) / (high - low)) * (max.x - min.x); };
    auto y_of = [&](double value) { return min.y + static_cast<float>(-std::log10(value) / decades) * (max.y - min.y); };

    char text[128];
    for (int i = 0; i <= decades; i++) {
        const float y = y_of(std::pow(10, -i));
        draw->AddLine(ImVec2(min.x, y), ImVec2(max.x, y), GRID);
        if (i == 0) std::snprintf(text, sizeof(text), "1");
        else std::snprintf(text, sizeof(text), "1e-%d", i);
        draw->AddText(ImVec2(min.x - 6 - ImGui::CalcTextSize(text).x, y - 7), LABEL, text);
    }
    const double step = grid_step(low, high);
    for (double line = std::ceil(low / step - 0.01); line * step <= high + 0.01; line++) {
        const double db = line * step;
        draw->AddLine(ImVec2(x_of(db), min.y), ImVec2(x_of(db), max.y), GRID);
        std::snprintf(text, sizeof(text), "%.*f", step < 1 ? 1 : 0, db);
        draw->AddText(ImVec2(x_of(db) - ImGui::CalcTextSize(text).x / 2, max.y + 3), LABEL, text);
    }
    const char* axis = "Eb/N0 (dB): less noise to the right";
    draw->AddText(ImVec2((min.x + max.x - ImGui::CalcTextSize(axis).x) / 2, max.y + 18), LABEL, axis);

    draw->PushClipRect(ImVec2(min.x, min.y - 4), ImVec2(max.x, max.y + 4), true);
    for (std::size_t i = 0; i < app.curves.size(); i++) {
        const Curve& curve = app.curves[i];
        const bool other = app.highlighted >= 0 && app.highlighted != static_cast<int>(i);
        const ImU32 color = fade(app.series[i].color, other ? 50 : 255);

        // Limit: dashed
        if (std::isfinite(curve.limit)) {
            const float x = x_of(curve.limit);
            for (float y = min.y; y < max.y; y += 10) draw->AddLine(ImVec2(x, y), ImVec2(x, std::min(y + 6, max.y)), fade(color, other ? 30 : 170), 1.5f);
        }

        std::vector<ImVec2> line;
        for (const Curve::Point* point : visible_points(curve)) line.push_back(ImVec2(x_of(point->eb_n0), y_of(std::max(rate(point->errors), 1e-12))));
        draw->AddPolyline(line.data(), static_cast<int>(line.size()), color, 2.0f);
        for (const ImVec2& point : line) draw->AddCircleFilled(point, 3, color);
    }

    // Values under the mouse
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const bool inside = ImGui::IsItemHovered() && mouse.x >= min.x && mouse.x <= max.x;
    if (inside) {
        const double db = low + static_cast<double>((mouse.x - min.x) / (max.x - min.x)) * (high - low);
        const double between = app.curves.empty() ? 1 : app.curves.back().mode.step; // the first one can have a bigger step
        app.cursor = std::round(db / between) * between;
        hovered = true;
    }
    if (std::isfinite(app.cursor)) draw->AddLine(ImVec2(x_of(app.cursor), min.y), ImVec2(x_of(app.cursor), max.y), LABEL);
    draw->PopClipRect();

    if (inside && ImGui::BeginTooltip()) {
        ImGui::Text("Eb/N0: %.2f dB", app.cursor);
        for (std::size_t i = 0; i < app.curves.size(); i++) {
            for (const Curve::Point* point : visible_points(app.curves[i])) {
                if (std::abs(point->eb_n0 - app.cursor) > 0.001) continue;
                const ImVec2 place = ImGui::GetCursorScreenPos();
                ImGui::GetWindowDrawList()->AddLine(ImVec2(place.x, place.y + 7), ImVec2(place.x + 16, place.y + 7), app.series[i].color, 2);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 22);
                ImGui::Text("%.1e", rate(point->errors));
                ImGui::SameLine();
                ImGui::TextDisabled("%s", app.series[i].name.c_str());
            }
        }
        ImGui::EndTooltip();
    }
    ImGui::EndChild();
}

static void show_number(double value, const char* format) {
    ImGui::TableNextColumn();
    if (std::isfinite(value)) ImGui::Text(format, value);
    else ImGui::TextDisabled("-");
}

// Also the legend of the graphs
static void show_table(App& app) {
    app.highlighted = -1;
    if (!ImGui::BeginTable("Modes", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp)) return;
    for (const char* name : {"Mode", "Bits per symbol", "Shannon limit", "Limit with this QAM", "Needed for FER 10 %", "Needed for FER 1 %", "From the limit", "State"}) {
        ImGui::TableSetupColumn(name);
    }
    ImGui::TableHeadersRow();

    for (std::size_t i = 0; i < app.curves.size(); i++) {
        const Curve& curve = app.curves[i];
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const ImVec2 place = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(place.x, place.y + 7), ImVec2(place.x + 18, place.y + 7), app.series[i].color, 3);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 26);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(70, 70, 80, 255));
        ImGui::Selectable(app.series[i].name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns);
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) app.highlighted = static_cast<int>(i);

        const double needed = curve.needed(0.01);
        show_number(curve.mode.bits_per_symbol, "%.2f");
        show_number(curve.shannon, "%.2f dB");
        show_number(curve.limit, "%.2f dB");
        show_number(curve.needed(0.1), "%.2f dB");
        show_number(needed, "%.2f dB");
        show_number(needed - curve.limit, "%.2f dB");
        ImGui::TableNextColumn();
        ImGui::TextDisabled(curve.finished ? "Finished" : "Measuring...");
    }
    ImGui::EndTable();
}

static void show_app(App& app) {
    const auto compare = static_cast<App::Compare>(app.compare);
    bool changed = false;

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Compare");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(190);
    changed |= ImGui::Combo("##compare", &app.compare, "Error corrections\0LDPC types\0Modulations\0Very low rates (CV-QKD)\0");
    const bool low_rates = compare == App::Compare::LowRates;
    if (low_rates) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130);
        changed |= ImGui::Combo("Block", &app.block, BLOCK_NAMES, IM_ARRAYSIZE(BLOCK_NAMES));
    }
    if (!low_rates && compare != App::Compare::Modulations) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130);
        changed |= ImGui::Combo("Modulation", &app.order, ORDER_NAMES, IM_ARRAYSIZE(ORDER_NAMES));
    }
    if (!low_rates && compare != App::Compare::Corrections) {
        // Only the LDPC codes have types
        const int first = compare == App::Compare::Types ? FIRST_LDPC : 0;
        int choice = app.fec - first;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(150);
        changed |= ImGui::Combo("Correction", &choice, FEC_NAMES + first, IM_ARRAYSIZE(FEC_NAMES) - first);
        app.fec = choice + first;
    }
    if (!low_rates && compare != App::Compare::Types) {
        ImGui::SameLine();
        ImGui::SetNextItemWidth(170);
        changed |= ImGui::Combo("LDPC type", &app.ldpc, TYPE_NAMES, 3);
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    changed |= ImGui::Combo("Precision", &app.precision, PRECISION_NAMES, 3);
    if (static_cast<App::Compare>(app.compare) == App::Compare::Types) app.fec = std::max(app.fec, FIRST_LDPC);
    if (changed) app.start();

    ImGui::SameLine();
    ImGui::BeginDisabled(app.curves.empty());
    if (ImGui::Button("Save CSV")) app.save();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (app.starting.valid()) ImGui::TextUnformatted("Building the codes...");
    else ImGui::TextUnformatted(app.message.c_str());

    const float table_height = ImGui::GetTextLineHeightWithSpacing() * (static_cast<float>(app.series.size()) + 3);
    const ImVec2 space = ImGui::GetContentRegionAvail();
    const ImVec2 size((space.x - ImGui::GetStyle().ItemSpacing.x) / 2, std::max(space.y - table_height, 150.0f));
    bool hovered = false;
    const int decades = static_cast<App::Compare>(app.compare) == App::Compare::LowRates ? 3 : app.precision + 3; // rarer errors cannot be measured
    draw_errors(app, "BER: part of the bits that are wrong", [](const ErrorCount& errors) { return errors.ber(); }, decades + 2, size, hovered);
    ImGui::SameLine();
    draw_errors(app, "FER: part of the packets that are lost", [](const ErrorCount& errors) { return errors.fer(); }, decades, size, hovered);
    if (!hovered) app.cursor = NAN;

    show_table(app);
    ImGui::TextDisabled("Dashed lines: a perfect code cannot work to the left of them with this QAM (Shannon). Move the mouse over a line of the table to see one curve.");
}

int main() {
    if (!glfwInit()) return 1;
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow* window = glfwCreateWindow(1200, 800, "RTTV performance", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // vsync

    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr; // nothing to remember
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    {
        App app;
        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();
            app.update();

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::Begin("Performance", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove);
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
        glfwHideWindow(window); // stopping can take a few seconds
    }

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
}
