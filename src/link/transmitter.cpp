#include "link/transmitter.hpp"

double packet_time(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm) {
    const std::size_t data_symbols = FrameCoder(settings).count_symbols(PACKET_DATA_SIZE);

    if (waveform == Waveform::SingleCarrier) {
        return static_cast<double>(sync_symbols().size() + HEADER_SYMBOLS + data_symbols) * PulseShaper::SAMPLES_PER_SYMBOL / SOUND_RATE;
    }

    // Packets are never cut between two blocks
    const std::size_t values = header_copies(data_symbols) * HEADER_SYMBOLS + data_symbols;
    const std::size_t room = ofdm.block_symbols() * (ofdm.carriers - ofdm.pilots);
    return ofdm.block_time() / static_cast<double>(room / values);
}

double link_speed(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm) {
    return PACKET_DATA_SIZE * 8 / packet_time(waveform, settings, ofdm) / 1000;
}

Transmitter::Transmitter(Waveform chosen, const OfdmSettings& settings) : waveform(chosen), ofdm(settings) {}

std::vector<float> Transmitter::send(const IQ& symbols, unsigned int qam_order) {
    if (waveform == Waveform::Ofdm) return ofdm.send(symbols, qam_order);

    IQ packet(sync_symbols());
    packet.append(symbols);
    return upconverter.convert(pulse_shaper.shape(packet), packet.getsize() * PulseShaper::SAMPLES_PER_SYMBOL);
}

std::vector<float> Transmitter::finish() {
    return waveform == Waveform::Ofdm ? ofdm.finish() : upconverter.finish();
}
