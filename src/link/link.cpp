#include "link/link.hpp"

#include "interleaver/block_interleaver.hpp"
#include "interleaver/random_interleaver.hpp"

#include <bit>
#include <cmath>
#include <stdexcept>

// DVB scrambler: 1 + x^14 + x^15
static const std::vector<std::size_t> SCRAMBLER_TAPS = {13, 14};
static const std::vector<bool> SCRAMBLER_SEED = {1, 0, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0};

Link::Link(const LinkSettings& link_settings)
    : settings(link_settings), qam(settings.qam_order), scrambler(SCRAMBLER_TAPS, SCRAMBLER_SEED), rng(std::random_device{}()) {
    switch (settings.interleaver) {
        case InterleaverType::None: break;
        case InterleaverType::Block: interleaver = std::make_unique<BlockInterleaver>(); break;
        case InterleaverType::Random: interleaver = std::make_unique<RandomInterleaver>(); break;
    }
}

const Modulation& Link::get_modulation() const {
    return qam;
}

IQ Link::modulate(const Frames& data) {
    Frames frames = data;

    if (interleaver) frames = interleaver->interleave(frames);
    if (settings.scrambler) frames = scrambler.scramble(frames);

    return qam.modulate(frames);
}

/**
 * @brief Add white Gaussian noise.
 *
 * Symbols have an average power of 1 and the RX filter does not change the noise
 * power, so this gives the wanted SNR on the received symbols.
 */
void Link::add_noise(IQ& signal) {
    // Half of the noise power on I, half on Q
    float noise_power = std::pow(10.0f, -settings.snr_db / 10.0f);
    std::normal_distribution<float> noise(0.0f, std::sqrt(noise_power / 2.0f));

    for (std::size_t i = 0; i < signal.getsize(); i++) {
        float I = noise(rng);
        float Q = noise(rng);
        signal.set_iq(i, signal.get_iq(i) + std::complex<float>(I, Q));
    }
}

Frames Link::demodulate(const IQ& symbols, std::size_t frame_count, std::size_t frame_size) {
    Frames frames = qam.demodulate(symbols, frame_size);
    frames.resize(frame_count); // above 256-QAM, the padding can add a byte at the end

    if (settings.scrambler) frames = scrambler.descramble(frames);
    if (interleaver) frames = interleaver->deinterleave(frames);

    return frames;
}

/**
 * @brief Send frames through the noisy channel and decode them.
 * @throws std::invalid_argument if the frames are empty or have different sizes.
 */
LinkResult Link::run(const Frames& data) {
    LinkResult result;
    if (data.empty()) return result;

    const std::size_t frame_size = data[0].getsize();

    for (const Frame& frame : data) {
        if (frame.getsize() != frame_size || frame_size < 2) {
            throw std::invalid_argument("Link frames must have the same size, at least 2 bytes");
        }
    }

    result.tx_symbols = modulate(data);
    result.tx_samples = pulse_shaper.shape(result.tx_symbols);

    result.rx_samples = result.tx_samples;
    add_noise(result.rx_samples);

    result.rx_symbols = pulse_shaper.unshape(result.rx_samples);
    result.decoded = demodulate(result.rx_symbols, data.size(), frame_size);

    for (std::size_t f = 0; f < data.size(); f++) {
        for (std::size_t i = 0; i < frame_size; i++) {
            uint8_t wrong_bits = data[f][i] ^ result.decoded[f][i];
            result.bit_errors += static_cast<std::size_t>(std::popcount(wrong_bits));
        }
    }

    return result;
}
