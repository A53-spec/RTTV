#include "signal/upconverter.hpp"
#include "modulation/qam.hpp"
#include "signal/pulse_shaper.hpp"
#include "signal/spectrum.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <stdexcept>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

#define CHECK_INVALID(expr) \
    do { \
        bool threw = false; \
        try { (void)(expr); } catch (const std::invalid_argument&) { threw = true; } \
        if (!threw) { std::printf("FAIL line %d: %s did not throw\n", __LINE__, #expr); failures++; } \
    } while (0)

static const double CARRIER = 10000.0 / 48000.0;

int main() {
    const PulseShaper shaper;

    for (unsigned int order : {4, 16, 256, 4096}) {
        // Send 20 blocks one after the other, as the app does
        QAM qam(order);
        Upconverter upconverter(CARRIER);
        Frames sent;
        std::vector<float> sound;

        for (int block = 0; block < 20; block++) {
            Frame frame(192);
            frame.fill_random();
            sent.push_back(frame);

            const IQ symbols = qam.modulate({frame});
            const std::size_t length = symbols.getsize() * PulseShaper::SAMPLES_PER_SYMBOL;
            const std::vector<float> part = upconverter.convert(shaper.shape(symbols), length);
            CHECK(part.size() == length);
            sound.insert(sound.end(), part.begin(), part.end());
        }
        const std::vector<float> tail = upconverter.finish();
        sound.insert(sound.end(), tail.begin(), tail.end());
        CHECK(upconverter.finish().empty());

        // Loud enough, without going above 1
        float highest = 0;
        for (float sample : sound) highest = std::max(highest, std::abs(sample));
        CHECK(highest > 0.3f && highest < 1.0f);

        // Shift back down to 0: every frame must come back, also across the blocks
        IQ received(sound.size());
        IQ real(sound.size());
        for (std::size_t i = 0; i < sound.size(); i++) {
            const double angle = -2 * std::numbers::pi * CARRIER * static_cast<double>(i);
            received.set_iq(i, 2 * sound[i] / Upconverter::LEVEL * std::complex<float>(std::polar(1.0, angle)));
            real.set_i(i, sound[i]);
        }
        Frames decoded = qam.demodulate(shaper.unshape(received), 192);
        decoded.resize(sent.size()); // zeros after the last symbol
        CHECK(decoded == sent);

        // The sound stays between 2.5 and 17.5 kHz, and nothing jumps between the blocks
        const std::vector<float> power = power_spectrum(real, 512);
        float inside = 0;
        float outside = 0;
        for (std::size_t i = 256; i < 512; i++) {
            const double frequency = static_cast<double>(i - 256) / 512 * 48000;
            if (frequency > 2000 && frequency < 18000) inside = std::max(inside, power[i]);
            else outside = std::max(outside, power[i]);
        }
        CHECK(outside < 1e-3f * inside); // -30 dB
    }

    for (double carrier : {0.0, -0.1, 0.5}) CHECK_INVALID(Upconverter(carrier));

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
