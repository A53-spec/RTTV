#pragma once

#include "link/packet.hpp"
#include "ofdm/ofdm.hpp"

// Packets sent in each block with these settings, at least 1
std::size_t packets_per_block(const CoderSettings& settings, const OfdmSettings& ofdm);

/**
 * @class OfdmTransmitter
 * @brief Packets -> continuous sound.
 *
 * The packets wait until there are enough of them to fill a block.
 */
class OfdmTransmitter {
    public:
        explicit OfdmTransmitter(const OfdmSettings& settings = {});

        // Returns nothing until a block is full, or cannot continue: other settings, or not the next frame.
        // data: PACKET_DATA_SIZE bytes
        std::vector<float> send(const PacketHeader& new_header, const Frame& data);
        std::vector<float> finish(); // what is left, when no other packet follows
        double waiting_time() const; // seconds of sound ready in the next block
    private:
        using Samples = OfdmPlan::Samples;

        void add_training();
        void add_block();                              // from the packets waiting
        void lower_peaks(Samples& carriers) const;     // of an OFDM symbol
        Samples to_samples(const Samples& carriers) const;
        void add_samples(const Samples& body, std::size_t prefix);
        std::vector<float> take_sound();

        OfdmPlan plan;
        Frames waiting;                           // packets of the next block
        PacketHeader header;                      // of this block
        std::size_t capacity = 1;                 // packets that it can hold

        Samples samples;                          // at the OFDM rate, the last EDGE are not finished
        Samples history;                          // last samples, for the filter
        double phase = 0;                         // of the center frequency, in turns
};
