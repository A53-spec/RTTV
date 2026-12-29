#pragma once

#include "image/image.hpp"
#include "modulation/modulation.hpp"

#include <complex>
#include <deque>
#include <vector>

// Picture on the graphics card, needed to show an Image
class Texture {
    public:
        Texture() = default;
        ~Texture();
        Texture(const Texture&) = delete;
        Texture& operator=(const Texture&) = delete;

        void update(const Image& image);
        void draw(float height) const; // as big as possible in the width left and this height
        void draw_stretched() const;   // in all the space left
    private:
        unsigned int id = 0;
        float width = 0;
        float height = 0;
};

/**
 * @class Waterfall
 * @brief Spectrums over time: one line each, the newest on top. Louder sounds are brighter.
 */
class Waterfall {
    public:
        void add_line(const std::vector<float>& power);
        void clear();
        void draw(float max_khz, float line_time); // line_time: seconds between two lines
    private:
        Image image{512, 256};
        Texture texture;
        bool changed = true;
};

// Symbols in blue and ideal points in red, in the space left
void draw_constellation(const std::deque<std::complex<float>>& points, const Modulation& modulation, bool ideal_on_top);

// Signal and noise received on each carrier in dB, from first to last (Hz), in the space left
void draw_channel(const std::vector<float>& levels, const std::vector<float>& noise, double first, double last);

// Spectrum of a sound in dB, from 0 to max_khz, in the space left
void draw_spectrum(const std::vector<float>& power, float max_khz);
