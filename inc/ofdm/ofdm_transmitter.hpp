#pragma once

#include "ofdm/ofdm.hpp"
#include "signal/iq.hpp"

/**
 * @class OfdmTransmitter
 * @brief Symbols of packets -> continuous sound.
 *
 * The end of a packet can wait for the next one, to fill an OFDM symbol together.
 */
class OfdmTransmitter {
    public:
        explicit OfdmTransmitter(const OfdmSettings& settings = {});

        std::vector<float> send(const IQ& packet); // from make_symbols()
        std::vector<float> finish(); // what is left, when no other packet follows
    private:
        using Samples = OfdmPlan::Samples;

        void add_training();
        void add_symbol(); // from the first values waiting
        Samples to_samples(const Samples& carriers) const;
        void add_samples(const Samples& body, std::size_t prefix);
        void fill_symbol();
        std::vector<float> take_sound();

        OfdmPlan plan;
        std::vector<std::complex<float>> waiting; // values not in an OFDM symbol yet
        std::size_t symbols = 0;                  // since the training, 0 before it
        bool started = false;

        Samples samples;                          // at the OFDM rate, the last EDGE are not finished
        Samples history;                          // last samples, for the filter
        double phase = 0;                         // of the center frequency, in turns
};
