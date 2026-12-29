#include "ui/widgets.hpp"

#include "imgui.h"
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

static const ImU32 BACKGROUND = IM_COL32(15, 15, 20, 255);
static const ImU32 GRID = IM_COL32(60, 60, 65, 255);
static const ImU32 LABEL = IM_COL32(180, 180, 180, 255);
static const ImU32 BLUE = IM_COL32(80, 200, 255, 200);
static const ImU32 RED = IM_COL32(255, 90, 90, 255);

// --- Texture ---

Texture::~Texture() {
    if (id != 0) glDeleteTextures(1, &id);
}

void Texture::update(const Image& image) {
    if (id == 0) glGenTextures(1, &id);

    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST); // keep wrong pixels sharp
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, static_cast<GLsizei>(image.width), static_cast<GLsizei>(image.height), 0,
                 GL_RGB, GL_UNSIGNED_BYTE, image.pixels.data());

    width = static_cast<float>(image.width);
    height = static_cast<float>(image.height);
}

void Texture::draw(float max_height) const {
    ImVec2 cursor = ImGui::GetCursorPos();
    float max_width = ImGui::GetContentRegionAvail().x;

    if (id != 0 && max_width > 0 && max_height > 0) {
        float zoom = std::min(max_width / width, max_height / height);
        ImVec2 size(width * zoom, height * zoom);

        ImGui::SetCursorPos(ImVec2(cursor.x + (max_width - size.x) / 2, cursor.y + (max_height - size.y) / 2));
        ImGui::Image(static_cast<ImTextureID>(id), size);
    }

    // Always use the same space, whatever the shape of the picture
    ImGui::SetCursorPos(cursor);
    ImGui::Dummy(ImVec2(std::max(max_width, 1.0f), std::max(max_height, 1.0f)));
}

// --- Plots ---

void draw_constellation(const std::deque<std::complex<float>>& points, const Modulation& modulation, bool ideal_on_top) {
    const float range = 1.6f; // I and Q go from -range to +range

    // Largest square that fits, centered
    ImVec2 space = ImGui::GetContentRegionAvail();
    ImVec2 corner = ImGui::GetCursorScreenPos();
    float size = std::max(std::min(space.x, space.y), 1.0f);
    ImVec2 min(corner.x + (space.x - size) / 2, corner.y);
    ImVec2 max(min.x + size, min.y + size);
    ImVec2 center(min.x + size / 2, min.y + size / 2);
    float scale = size / (2 * range);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(min, max, true);
    draw->AddRectFilled(min, max, BACKGROUND);
    draw->AddLine(ImVec2(min.x, center.y), ImVec2(max.x, center.y), GRID);
    draw->AddLine(ImVec2(center.x, min.y), ImVec2(center.x, max.y), GRID);

    // On screen y goes down, so Q is flipped
    auto draw_point = [&](std::complex<float> iq, float radius, ImU32 color) {
        float x = center.x + iq.real() * scale;
        float y = center.y - iq.imag() * scale;
        draw->AddRectFilled(ImVec2(x - radius, y - radius), ImVec2(x + radius, y + radius), color);
    };

    // Ideal points: a square grid, up to the point closest to the top right corner
    int levels = static_cast<int>(std::lround(std::sqrt(modulation.get_order())));
    float outer = modulation.nearest({10, 10}).real();
    float step = 2 * outer / static_cast<float>(levels - 1);
    float radius = levels > 16 ? 0.5f : 2.0f;

    auto draw_ideal = [&] {
        for (int i = 0; i < levels; i++) {
            for (int j = 0; j < levels; j++) {
                draw_point({step * static_cast<float>(i) - outer, step * static_cast<float>(j) - outer}, radius, RED);
            }
        }
    };

    if (!ideal_on_top) draw_ideal();
    for (std::complex<float> point : points) draw_point(point, ideal_on_top ? 1.0f : radius + 0.5f, BLUE);
    if (ideal_on_top) draw_ideal();

    draw->AddText(ImVec2(max.x - 14, center.y + 4), LABEL, "I");
    draw->AddText(ImVec2(center.x + 6, min.y + 4), LABEL, "Q");
    draw->PopClipRect();
}

void draw_spectrum(const std::vector<float>& power) {
    const float top = 10.0f; // dB
    const float bottom = -70.0f;

    ImVec2 min = ImGui::GetCursorScreenPos();
    ImVec2 space = ImGui::GetContentRegionAvail();
    ImVec2 max(min.x + std::max(space.x, 1.0f), min.y + std::max(space.y, 1.0f));

    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(min, max, true);
    draw->AddRectFilled(min, max, BACKGROUND);

    auto y_of = [&](float db) { return min.y + (top - db) / (top - bottom) * (max.y - min.y); };
    auto x_of = [&](float frequency) { return min.x + (frequency + 0.5f) * (max.x - min.x); };

    char text[32];
    for (float db = 0; db > bottom; db -= 20) {
        draw->AddLine(ImVec2(min.x, y_of(db)), ImVec2(max.x, y_of(db)), GRID);
        std::snprintf(text, sizeof(text), "%.0f dB", db);
        draw->AddText(ImVec2(min.x + 4, y_of(db) + 2), LABEL, text);
    }
    for (float frequency : {-0.25f, 0.0f, 0.25f}) {
        draw->AddLine(ImVec2(x_of(frequency), min.y), ImVec2(x_of(frequency), max.y), GRID);
        std::snprintf(text, sizeof(text), "%.2f", frequency);
        draw->AddText(ImVec2(x_of(frequency) + 4, max.y - 16), LABEL, text);
    }

    std::vector<ImVec2> line;
    for (std::size_t i = 0; i < power.size(); i++) {
        float db = 10.0f * std::log10(std::max(power[i], 1e-12f));
        float frequency = static_cast<float>(i) / static_cast<float>(power.size()) - 0.5f;
        line.push_back(ImVec2(x_of(frequency), y_of(db)));
    }
    if (!line.empty()) draw->AddPolyline(line.data(), static_cast<int>(line.size()), BLUE, 0, 1.5f);

    draw->PopClipRect();
}
