#pragma once

#include <complex>
#include <cstddef>
#include <vector>

/*
 * OFDM: the symbols are sent on many slow carriers at the same time.
 *
 *     [prefix][training][training] then [prefix][carriers] [prefix][carriers]...
 *
 * - The two identical trainings give the start, the frequency error and the level of each carrier.
 * - The prefix repeats the end of each OFDM symbol: echoes shorter than it do no harm.
 * - Pilots are known values in each OFDM symbol, to follow the speed of the sound cards.
 *
 * A block is a training and the OFDM symbols that follow it. The values of its packets are
 * mixed in the whole block: a short noise damages all of them a little, instead of destroying
 * a few. So the packets are only known at the end of the block.
 */

// The header is sent several times before long data: without it, a packet that is still readable
// would be lost. data_symbols: count of values after the header
constexpr std::size_t header_copies(std::size_t data_symbols) {
    if (data_symbols >= 1000) return 3;
    return data_symbols >= 380 ? 2 : 1;
}
static constexpr std::size_t MAX_HEADER_COPIES = 3;

/**
 * @brief What can be changed. TX and RX must use the same values.
 */
struct OfdmSettings {
    // Good for a speaker and a microphone in a room: 2.5 to 5.5 kHz
    double center = 4000;        // Hz, middle of the signal
    std::size_t carriers = 1023; // with the pilots
    std::size_t pilots = 56;     // more: follows changes better. Fewer: faster
    std::size_t fft_size = 2048; // 128 to 4096, a power of 2. Bigger: closer and slower carriers, longer echoes accepted

    bool operator==(const OfdmSettings&) const = default;

    double spacing() const;     // Hz between two carriers
    double bandwidth() const;   // Hz
    std::size_t max_carriers() const;
    std::size_t block_symbols() const;  // OFDM symbols after each training
    double block_time() const;          // seconds, with the training

    // The closest values that work
    OfdmSettings limited() const;
};

/**
 * @class OfdmPlan
 * @brief Everything that TX and RX compute from the settings.
 */
class OfdmPlan {
    public:
        using Samples = std::vector<std::complex<float>>;

        static constexpr std::size_t SOUND_RATE = 48000;  // Hz
        static constexpr std::size_t DECIMATION = 8;      // sound samples for each OFDM sample
        static constexpr std::size_t RATE = SOUND_RATE / DECIMATION;
        static constexpr std::size_t EDGE = 4;            // samples: smooth start and end, for a clean spectrum
        static constexpr float PILOT_LEVEL = 1.4f;        // a bit louder than the data

        // Throws std::invalid_argument if the settings do not work: see OfdmSettings::limited()
        explicit OfdmPlan(const OfdmSettings& settings);

        OfdmSettings settings;
        std::size_t prefix;               // samples
        std::size_t symbol;               // samples, with the prefix
        std::size_t training_size;        // samples, with the prefix
        std::size_t block_symbols;        // after each training

        std::vector<bool> is_pilot;       // for each carrier

        // Carrier used by each data value of an OFDM symbol. Neighbours are far from each other,
        // because an echo often removes several carriers in a row
        std::vector<std::size_t> data_carriers;

        // Place of each value of the packets in a block: OFDM symbol x data_carriers.size() + data carrier
        std::vector<std::size_t> block_order;

        Samples training;                 // values of the carriers

        // Low-pass filter used to change the sample rate. Symmetric, sum of 1
        std::vector<float> rate_filter;

        // Place of a carrier in the FFT. The middle one is at 0 Hz
        std::size_t bin(std::size_t carrier) const {
            return (carrier + settings.fft_size - settings.carriers / 2) % settings.fft_size;
        }

        // +1 or -1, for the pilots and the empty places. symbol: number since the training
        float random_sign(std::size_t symbol, std::size_t carrier) const;
};
