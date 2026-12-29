#pragma once

#include "signal/frame.hpp"
#include "signal/iq.hpp"

class Modulation {
    public:
        virtual ~Modulation() = default;
        
        virtual IQ modulate(const Frames& signal) = 0;
        virtual Frames demodulate(const IQ& signal, std::size_t frame_size) = 0;

        virtual unsigned int get_order() const = 0;

        // Constellation point closest to a received symbol
        virtual std::complex<float> nearest(std::complex<float> symbol) const = 0;
    private:
};