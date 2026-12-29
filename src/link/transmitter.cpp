#include "link/transmitter.hpp"

double packet_time(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm) {
    const std::size_t data_symbols = FrameCoder(settings).count_symbols(PACKET_DATA_SIZE);

    if (waveform == Waveform::SingleCarrier) {
        return static_cast<double>(sync_symbols().size() + HEADER_SYMBOLS + data_symbols) * PulseShaper::SAMPLES_PER_SYMBOL / SOUND_RATE;
    }

    // Each training is shared by the packets that follow. Before it, half of an OFDM symbol is empty on average
    const double size = static_cast<double>(ofdm.fft_size);
    const double followers = static_cast<double>(ofdm.symbols_per_training());
    const double time = (followers + 0.5) * 1.25 * size + 2.25 * size; // in samples: see OfdmPlan
    const double symbols = static_cast<double>(header_copies(data_symbols) * HEADER_SYMBOLS + data_symbols);
    return symbols / static_cast<double>(ofdm.carriers - ofdm.pilots) * time / followers / OfdmPlan::RATE;
}

double link_speed(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm) {
    return PACKET_DATA_SIZE * 8 / packet_time(waveform, settings, ofdm) / 1000;
}

Transmitter::Transmitter(Waveform chosen, const OfdmSettings& settings) : waveform(chosen), ofdm(settings) {}

std::vector<float> Transmitter::send(const IQ& symbols) {
    if (waveform == Waveform::Ofdm) return ofdm.send(symbols);

    IQ packet(sync_symbols());
    packet.append(symbols);
    return upconverter.convert(pulse_shaper.shape(packet), packet.getsize() * PulseShaper::SAMPLES_PER_SYMBOL);
}

std::vector<float> Transmitter::finish() {
    return waveform == Waveform::Ofdm ? ofdm.finish() : upconverter.finish();
}
