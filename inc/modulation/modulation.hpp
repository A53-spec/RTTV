#pragma once

#include "signal/frame.hpp"
#include "signal/iq.hpp"

class Modulation {
    public:
        virtual ~Modulation() = default;
        
        virtual IQ modulate(const Frames& signal) = 0;
        virtual Frames demodulate(const IQ& signal, std::size_t frame_size) = 0;

        // Same bits as demodulate(), but tells how sure they are: positive = 0, negative = 1, close to zero = not sure.
        // Bit i is getbit(i / 8, i % 8) of the bytes.
        // weights: one per symbol, higher when it has less noise. Empty = all the same
        virtual std::vector<float> soft_demodulate(const IQ& signal, const std::vector<float>& weights = {}) const = 0;

        virtual unsigned int get_order() const = 0;

        // Constellation point closest to a received symbol
        virtual std::complex<float> nearest(std::complex<float> symbol) const = 0;
    private:
};