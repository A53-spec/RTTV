#include "link/transmitter.hpp"
#include <cmath>
#include <cstdio>

static int failures = 0;

#define CHECK(cond) \
    do { if (!(cond)) { std::printf("FAIL line %d: %s\n", __LINE__, #cond); failures++; } } while (0)

int main() {
    // The time given for a packet is right for both waveforms, with any OFDM settings
    for (const OfdmSettings& ofdm : {OfdmSettings{}, {1800, 127, 14, 256}, {700, 16, 4, 128}, {4000, 2047, 112, 4096}})
    for (Waveform waveform : {Waveform::SingleCarrier, Waveform::Ofdm}) {
        for (unsigned int order : {4, 64, 4096}) {
            for (FecType fec : {FecType::None, FecType::Ldpc12}) {
                const CoderSettings settings = {order, InterleaverType::Block, true, fec};
                Transmitter transmitter(waveform, ofdm);
                CHECK(transmitter.get_waveform() == waveform);

                Frame data(PACKET_DATA_SIZE);
                std::size_t samples = 0;
                int count = 0;
                bool full = false; // OFDM gives a sound when it has enough packets for a block
                while (count < 20 || !full) {
                    data.fill_random();
                    const std::size_t size = transmitter.send({.settings = settings, .frame_index = static_cast<uint16_t>(count)}, data).size();
                    full = size > 0;
                    samples += size;
                    count++;
                }
                const double time = static_cast<double>(samples) / SOUND_RATE / count;
                CHECK(std::abs(time / packet_time(waveform, settings, ofdm) - 1) < 0.02);

                // The end is given once
                transmitter.send({.settings = settings}, data);
                CHECK(!transmitter.finish().empty());
                CHECK(transmitter.finish().empty());
            }
        }
    }

    if (failures == 0) std::printf("All tests passed\n");
    return failures != 0;
}
