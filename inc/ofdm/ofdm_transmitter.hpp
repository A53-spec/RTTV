#pragma once

#include "ofdm/ofdm.hpp"
#include "signal/iq.hpp"

/**
 * @class OfdmTransmitter
 * @brief Symbols of packets -> continuous sound.
 *
 * The packets wait until there are enough of them to fill a block.
 */
class OfdmTransmitter {
    public:
        explicit OfdmTransmitter(const OfdmSettings& settings = {});

        // packet: from make_symbols(). Returns nothing until a block is full
        std::vector<float> send(const IQ& packet, unsigned int qam_order);
        std::vector<float> finish(); // what is left, when no other packet follows
        double waiting_time() const; // seconds of sound ready in the next block
    private:
        using Samples = OfdmPlan::Samples;

        void add_training();
        void add_block();                              // from the values waiting
        void lower_peaks(Samples& carriers) const;     // of an OFDM symbol
        Samples to_samples(const Samples& carriers) const;
        void add_samples(const Samples& body, std::size_t prefix);
        std::vector<float> take_sound();

        OfdmPlan plan;
        std::vector<std::complex<float>> waiting; // values of the next block
        unsigned int order = 4;                   // QAM of the next block

        Samples samples;                          // at the OFDM rate, the last EDGE are not finished
        Samples history;                          // last samples, for the filter
        double phase = 0;                         // of the center frequency, in turns
};
