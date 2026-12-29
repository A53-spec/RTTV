#include "link/transmitter.hpp"
#include <cmath>
#include <cstdio>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

int main() {
    // The time given for a packet is right for both waveforms, with any OFDM settings
    for (const OfdmSettings& ofdm : {OfdmSettings{}, {1800, 127, 14, 256}, {600, 16, 4, 128}})
    for (Waveform waveform : {Waveform::SingleCarrier, Waveform::Ofdm}) {
        for (unsigned int order : {4, 64, 4096}) {
            for (FecType fec : {FecType::None, FecType::Ldpc12}) {
                const CoderSettings settings = {order, InterleaverType::Block, true, fec};
                Transmitter transmitter(waveform, ofdm);
                CHECK(transmitter.get_waveform() == waveform);

                Frame data(PACKET_DATA_SIZE);
                std::size_t samples = 0;
                for (int i = 0; i < 200; i++) {
                    data.fill_random();
                    samples += transmitter.send(make_symbols({.settings = settings}, data)).size();
                }
                const double time = static_cast<double>(samples) / SOUND_RATE / 200;
                CHECK(std::abs(time / packet_time(waveform, settings, ofdm) - 1) < 0.06);

                // The end is given once
                CHECK(!transmitter.finish().empty());
                CHECK(transmitter.finish().empty());
            }
        }
    }

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
