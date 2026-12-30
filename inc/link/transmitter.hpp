#pragma once

#include "link/packet.hpp"
#include "ofdm/ofdm_transmitter.hpp"
#include "signal/pulse_shaper.hpp"
#include "signal/upconverter.hpp"

// How the symbols become a sound
enum class Waveform {
    SingleCarrier, // one after the other, very fast: 15 kHz
    Ofdm           // on many slow carriers: about 3 kHz, and less sensitive to echoes
};

static constexpr double SOUND_RATE = 48000;             // Hz
static constexpr double SINGLE_CARRIER_CENTER = 10000;  // Hz, the sound goes from 2.5 to 17.5 kHz

// Average time to send one packet, in seconds
double packet_time(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm = {});

// Speed of the data without everything that is added to it, in kbit/s
double link_speed(Waveform waveform, const CoderSettings& settings, const OfdmSettings& ofdm = {});

/**
 * @class Transmitter
 * @brief Packets -> continuous sound.
 */
class Transmitter {
    public:
        explicit Transmitter(Waveform waveform, const OfdmSettings& ofdm = {});

        // symbols: from make_symbols(). OFDM returns nothing until it has a full block of packets
        std::vector<float> send(const IQ& symbols, unsigned int qam_order);
        std::vector<float> finish(); // end of the sound, when no other packet follows
        double waiting_time() const { return waveform == Waveform::Ofdm ? ofdm.waiting_time() : 0; } // seconds, sent but not returned yet

        Waveform get_waveform() const { return waveform; }
    private:
        Waveform waveform;
        PulseShaper pulse_shaper;
        Upconverter upconverter{SINGLE_CARRIER_CENTER / SOUND_RATE};
        OfdmTransmitter ofdm;
};
