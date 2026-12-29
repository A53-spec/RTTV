/**
 * @file iq.hpp
 * @brief Definition of the IQ class and related utility functions.
 */
#pragma once

#include <memory>
#include <vector>
#include <complex>
#include <iostream>

/**
 * @class IQ
 * @brief Container for a sequence of complex I/Q samples.
 *
 * This class manages a dynamically allocated buffer of std::complex<float>
 * representing I/Q data. It provides basic manipulation utilities such as
 * scaling, random filling, upsampling, downsampling, and power calculation.
 * @note The class uses std::unique_ptr<float[]> for internal storage.
 */
class IQ {
	public:
        // --- Constructors ------------------------------------------------------

		IQ();
        IQ(std::size_t size);
        IQ(const std::vector<std::complex<float>>& other);
        IQ(const std::vector<std::complex<float>>&& other);
		IQ(const std::vector<float>& real, const std::vector<float>& imag);
		IQ(IQ&& other);
		IQ(const IQ& other);
		~IQ();

		// --- Operators ---------------------------------------------------------
        
        IQ& operator=(const IQ& other);
		IQ& operator=(IQ&& other);
        
        // --- Value Manipulation ------------------------------------------------
    			
		void set_iq(std::size_t index, float I, float Q);
		void set_iq(std::size_t index, std::complex<float> iq);
		void set_i(std::size_t index, float I);
		void set_q(std::size_t index, float Q);
		std::complex<float> get_iq(std::size_t index) const; 
		float get_i(std::size_t index) const;
		float get_q(std::size_t index) const;

        // --- Utility Functions -------------------------------------------------
		std::size_t getsize(void) const;
		void print(void) const;
		void clear(void);
		void append(const IQ& other);
		IQ slice(std::size_t start, std::size_t size) const;
	private:
		std::size_t signal_size;
		std::unique_ptr<std::complex<float>[]> signal_data;
};