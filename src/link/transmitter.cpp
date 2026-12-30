#include "link/transmitter.hpp"

double packet_time(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm) {
    if (waveform == Waveform::SingleCarrier) {
        return static_cast<double>(sync_symbols().size() + HEADER_SYMBOLS + count_symbols(settings, 1)) * PulseShaper::SAMPLES_PER_SYMBOL / SOUND_RATE;
    }

    return ofdm.block_time() / static_cast<double>(packets_per_block(settings, ofdm));
}

double link_speed(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm) {
    return PACKET_DATA_SIZE * 8 / packet_time(waveform, settings, ofdm) / 1000;
}

Transmitter::Transmitter(Waveform chosen, const OfdmSettings& settings) : waveform(chosen), ofdm(settings) {}

std::vector<float> Transmitter::send(const PacketHeader& header, const Frame& data) {
    if (waveform == Waveform::Ofdm) return ofdm.send(header, data);

    const IQ packet = make_packet(header, data);
    return upconverter.convert(pulse_shaper.shape(packet), packet.getsize() * PulseShaper::SAMPLES_PER_SYMBOL);
}

std::vector<float> Transmitter::finish() {
    return waveform == Waveform::Ofdm ? ofdm.finish() : upconverter.finish();
}
