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
    private:
        unsigned int id = 0;
        float width = 0;
        float height = 0;
};

// Symbols in blue and ideal points in red, in the space left
void draw_constellation(const std::deque<std::complex<float>>& points, const Modulation& modulation, bool ideal_on_top);

// Spectrum of a sound in dB, from 0 to max_khz, in the space left
void draw_spectrum(const std::vector<float>& power, float max_khz);
