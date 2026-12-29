#include "link/packet_receiver.hpp"

#include "signal/pulse_shaper.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>

static const std::size_t STEP = PulseShaper::SAMPLES_PER_SYMBOL;

// Sync match from 0 to 1: noise stays below 0.15, a perfect signal gives 1
static const float SYNC_THRESHOLD = 0.25f;
static const std::size_t PEAK_WINDOW = 32; // samples checked after the threshold, to find the best one

// The equalizer uses 2 samples per symbol, 8 symbols before and after
static const std::size_t EQUALIZER_SIZE = 32;
static const std::size_t EQUALIZER_STEP = STEP / 2;
static const std::size_t MARGIN = EQUALIZER_SIZE / 2 * EQUALIZER_STEP;

// Part of the bits that are different in two signals, from 0 to 1
static float compare_bits(const IQ& a, const IQ& b, QAM qam) {
    const Frame difference = qam.demodulate(a, a.getsize() * 2)[0] ^ qam.demodulate(b, b.getsize() * 2)[0];
    int count = 0;
    for (std::size_t i = 0; i < difference.getsize(); i++) count += std::popcount(difference[i]);
    return static_cast<float>(count) / static_cast<float>(difference.getsize() * 8);
}

PacketReceiver::PacketReceiver(double carrier_frequency) : carrier(carrier_frequency) {
    // One pulse alone is the filter itself
    const IQ shape = PulseShaper().shape(IQ(std::vector<std::complex<float>>{1}));
    for (std::size_t i = 0; i < shape.getsize(); i++) pulse.push_back(shape.get_i(i));

    unfiltered.resize(pulse.size() - 1);
    samples.resize(MARGIN);
    search = MARGIN;
}

// Shift the sound down to 0 Hz and apply the filter
void PacketReceiver::filter_sound(const std::vector<float>& sound) {
    for (float value : sound) {
        const double angle = -2 * std::numbers::pi * phase;
        unfiltered.push_back(value * std::complex<float>(std::polar(1.0, angle)));
        phase = std::fmod(phase + carrier, 1.0);
    }

    for (std::size_t n = 0; n + pulse.size() <= unfiltered.size(); n++) {
        std::complex<float> sum = 0;
        for (std::size_t i = 0; i < pulse.size(); i++) sum += unfiltered[n + i] * pulse[i];
        samples.push_back(sum);
    }

    unfiltered.erase(unfiltered.begin(), unfiltered.end() - static_cast<std::ptrdiff_t>(pulse.size() - 1));
}

// How much the samples at this position look like the sync symbols, from 0 to 1
float PacketReceiver::sync_match(std::size_t position) const {
    const auto& sync = sync_symbols();
    std::complex<float> sum = 0;
    float energy = 0;

    for (std::size_t i = 0; i < sync.size(); i++) {
        const std::complex<float> sample = samples[position + i * STEP];
        sum += sample * std::conj(sync[i]);
        energy += std::norm(sample);
    }

    if (energy < 1e-9f) return 0; // silence
    return std::norm(sum) / (energy * static_cast<float>(sync.size()));
}

std::complex<float> PacketReceiver::equalize(const Samples& equalizer, std::size_t position) const {
    std::complex<float> sum = 0;
    for (std::size_t i = 0; i < EQUALIZER_SIZE; i++) {
        sum += equalizer[i] * samples[position - MARGIN + i * EQUALIZER_STEP];
    }
    return sum;
}

/**
 * Find the filter that turns the received sync into the known one with the smallest error
 * (least squares). It is the solution of a system of EQUALIZER_SIZE linear equations.
 */
PacketReceiver::Samples PacketReceiver::compute_equalizer(std::size_t start) const {
    using Complex = std::complex<double>;
    const std::size_t size = EQUALIZER_SIZE;
    const auto& sync = sync_symbols();

    std::vector<std::vector<Complex>> matrix(size, std::vector<Complex>(size + 1)); // last column: right side

    for (std::size_t k = 0; k < sync.size(); k++) {
        const std::complex<float>* input = &samples[start + k * STEP - MARGIN];
        for (std::size_t row = 0; row < size; row++) {
            const Complex value = std::conj(Complex(input[row * EQUALIZER_STEP]));
            for (std::size_t col = 0; col < size; col++) matrix[row][col] += value * Complex(input[col * EQUALIZER_STEP]);
            matrix[row][size] += value * Complex(sync[k]);
        }
    }

    // Avoid huge values for the frequencies where there is no signal
    double average = 0;
    for (std::size_t i = 0; i < size; i++) average += matrix[i][i].real() / static_cast<double>(size);
    for (std::size_t i = 0; i < size; i++) matrix[i][i] += 1e-5 * average;

    // Gaussian elimination. The diagonal is never zero with this kind of matrix
    for (std::size_t i = 0; i < size; i++) {
        for (std::size_t row = i + 1; row < size; row++) {
            const Complex factor = matrix[row][i] / matrix[i][i];
            for (std::size_t col = i; col <= size; col++) matrix[row][col] -= factor * matrix[i][col];
        }
    }

    Samples equalizer(size);
    std::vector<Complex> solution(size);
    for (std::size_t i = size; i-- > 0;) {
        Complex value = matrix[i][size];
        for (std::size_t col = i + 1; col < size; col++) value -= matrix[i][col] * solution[col];
        solution[i] = value / matrix[i][i];
        equalizer[i] = std::complex<float>(solution[i]);
    }

    return equalizer;
}

std::vector<ReceivedPacket> PacketReceiver::process(const std::vector<float>& sound) {
    filter_sound(sound);

    std::vector<ReceivedPacket> packets;
    const std::size_t header_start = sync_symbols().size() * STEP;
    const std::size_t data_start = header_start + HEADER_SYMBOLS * STEP;

    // Stop when the header of a packet starting here could be incomplete
    while (search + PEAK_WINDOW + data_start + MARGIN < samples.size()) {
        if (sync_match(search) < SYNC_THRESHOLD) {
            search++;
            continue;
        }

        std::size_t start = search;
        float best = 0;
        for (std::size_t i = search; i < search + PEAK_WINDOW; i++) {
            const float match = sync_match(i);
            if (match > best) {
                best = match;
                start = i;
            }
        }

        const Samples equalizer = compute_equalizer(start);

        // The two sound cards never have exactly the same speed: the symbols turn slowly.
        // Follow them by looking at the angle to the closest point
        float angle = 0;
        float speed = 0;
        auto read_symbols = [&](std::size_t position, std::size_t count, const Modulation& modulation, float& error) {
            IQ symbols(count);
            error = 0;
            for (std::size_t i = 0; i < count; i++) {
                const std::complex<float> symbol = equalize(equalizer, position + i * STEP) * std::polar(1.0f, -angle);
                const std::complex<float> ideal = modulation.nearest(symbol);
                // Slow enough to not follow the noise when many decisions are wrong
                const float turn = std::clamp((symbol * std::conj(ideal)).imag(), -0.3f, 0.3f);
                speed += 0.0004f * turn;
                angle += speed + 0.03f * turn;

                symbols.set_iq(i, symbol);
                error += std::norm(symbol - ideal) / static_cast<float>(count);
            }
            return symbols;
        };

        const QAM header_qam(4);
        float error = 0;
        const IQ header_symbols = read_symbols(start + header_start, HEADER_SYMBOLS, header_qam, error);
        const auto header = decode_header(header_symbols);
        if (!header) {
            search = start + PEAK_WINDOW; // false alarm, or damaged
            continue;
        }

        FrameCoder coder(header->settings);
        const std::size_t data_symbols = coder.count_symbols(PACKET_DATA_SIZE);
        const std::size_t end = start + data_start + data_symbols * STEP;
        if (end + MARGIN > samples.size()) break; // wait for the rest

        ReceivedPacket packet;
        packet.header = *header;
        packet.symbols = read_symbols(start + data_start, data_symbols, coder.get_modulation(), error);
        packet.data = coder.decode(packet.symbols, 1, PACKET_DATA_SIZE)[0];
        packet.intact = crc16(packet.data.data(), PACKET_DATA_SIZE) == header->data_crc;
        if (packet.intact && header->settings.fec != FecType::None) {
            // Send the right data again, to see which bits were wrong
            packet.repaired = compare_bits(packet.symbols, coder.encode({packet.data}), QAM(header->settings.qam_order));
        }
        packet.quality = -10.0f * std::log10(std::max(error, 1e-9f));
        packets.push_back(std::move(packet));

        search = end - 4 * STEP; // the next packet can start right after this one
    }

    // Forget the samples already used
    const std::size_t used = search - MARGIN;
    samples.erase(samples.begin(), samples.begin() + static_cast<std::ptrdiff_t>(used));
    search = MARGIN;

    return packets;
}
