/**
 * @file iq.cpp
 * @brief Implementation of the IQ class methods.
 */

#include "signal/iq.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

// --- Constructors ------------------------------------------------------

/**
 * @brief Default constructor. Creates an empty IQ signal.
 */
IQ::IQ() : signal_size(0), signal_data(nullptr) {};

/**
 * @brief Construct a IQ signal with a given size.
 * @param size Number of element to allocate for the IQ signal.
 */
IQ::IQ(std::size_t size) : signal_size(size), signal_data(std::make_unique<std::complex<float>[]>(signal_size)) {}

/**
 * @brief Construct a IQ signal from a const vector of std::complex<float>.
 * @param other Vector of std::complex<float> to copy into the IQ signal.
 */
IQ::IQ(const std::vector<std::complex<float>>& other) : signal_size(other.size()), signal_data(std::make_unique<std::complex<float>[]>(signal_size)) {
	std::copy(other.begin(), other.end(), signal_data.get());
}

/**
 * @brief Construct a IQ signal by moving from a vector of std::complex<float>.
 * @param other Vector of std::complex<float> to move into the IQ signal.
 */
IQ::IQ(const std::vector<std::complex<float>>&& other) : signal_size(other.size()), signal_data(std::make_unique<std::complex<float>[]>(signal_size)) {
	std::move(other.begin(), other.end(), signal_data.get());
}

/**
 * @brief Construct an IQ signal by combining two float vectors for I and Q.
 * @param real Vector containing the I (real) parts of the signal.
 * @param imag Vector containing the Q (imag) parts of the signal.
 * @note If vectors are empty or of different sizes, signal will be empty.
 */
IQ::IQ(const std::vector<float>& real, const std::vector<float>& imag) {
    signal_size = real.size();

    if (real.size() == imag.size() && signal_size > 0) {
        signal_data = std::make_unique<std::complex<float>[]>(signal_size);

        for (std::size_t i = 0; i < signal_size; ++i) {
            signal_data[i] = std::complex<float>(real[i], imag[i]);
        }
    } else {
        signal_size = 0;
        signal_data = nullptr;
    }
}

/**
 * @brief Move constructor.
 * @param other IQ signal to move from.
 */
IQ::IQ(IQ&& other) : signal_size(other.signal_size), signal_data(std::move(other.signal_data)) {
	other.signal_size = 0;
}

/**
 * @brief Copy constructor.
 * @param other IQ signal to copy from.
 */
IQ::IQ(const IQ& other) : signal_size(other.signal_size), signal_data(std::make_unique<std::complex<float>[]>(signal_size)) {
	if (signal_size > 0) std::copy(other.signal_data.get(), other.signal_data.get() + signal_size, signal_data.get());
}

/**
 * @brief Destructor.
 */
IQ::~IQ() {};

// --- Operators ---------------------------------------------------------

/**
 * @brief Copy assignment operator.
 * @param other IQ signal to copy from.
 * @return Reference to the current object.
 */
IQ& IQ::operator=(const IQ& other) {
	if (this == &other) return *this;
			
	signal_size = other.signal_size;
	signal_data = std::make_unique<std::complex<float>[]>(other.signal_size);
	std::copy(other.signal_data.get(), other.signal_data.get() + signal_size, signal_data.get());
	return *this;
}

/**
 * @brief Move assignment operator.
 * @param other IQ signal to move from.
 * @return Reference to the current object.
 */
IQ& IQ::operator=(IQ&& other)  {
	if (this != &other) {
		signal_size = other.signal_size;
		signal_data = std::move(other.signal_data);
		other.signal_size = 0;
	}

	return *this;
}


// --- Value Manipulation ------------------------------------------------

/**
 * @brief Set a single IQ sample by specifying I and Q values.
 * @param index Index of the sample to set.
 * @param I Real part of the sample.
 * @param Q Imaginary part of the sample.
 */
void IQ::set_iq(std::size_t index, float I, float Q) {
	if (index >= getsize()) {
		return;	
	}
	
	signal_data[index].real(I);
	signal_data[index].imag(Q);
}

/**
 * @brief Set a single IQ sample by specifying a complex value.
 * @param index Index of the sample to set.
 * @param iq Complex value to set.
 */
void IQ::set_iq(std::size_t index, std::complex<float> iq) {
	if (index >= getsize()) {
		return;	
	}
	
	signal_data[index].real(iq.real());
	signal_data[index].imag(iq.imag());
}

void IQ::set_i(std::size_t index, float I) {
	if (index >= getsize()) {
		return;	
	}

	signal_data[index].real(I);
}

void IQ::set_q(std::size_t index, float Q) {
	if (index >= getsize()) {
		return;	
	}

	signal_data[index].imag(Q);
}

/**
 * @brief Get a single IQ sample.
 * @param index Index of the sample to retrieve.
 * @return Complex value at the specified index.
 * @throws std::out_of_range if index >= signal size.
 */
std::complex<float> IQ::get_iq(std::size_t index) const {
	if (index >= getsize()) {
		throw std::out_of_range("IQ index [" + std::to_string(index) + "] out of bounds (size=" + std::to_string(getsize()) + ")");
	}

	return signal_data[index];
}

/**
 * @brief Get the real part (I) of a sample.
 * @param index Index of the sample.
 * @return Real part of the sample.
 * @throws std::out_of_range if index >= signal size.
 */
float IQ::get_i(std::size_t index) const {
	if (index >= getsize()) {
		throw std::out_of_range("IQ index [" + std::to_string(index) + "] out of bounds (size=" + std::to_string(getsize()) + ")");
	}

	return signal_data[index].real();
}


/**
 * @brief Get the imaginary part (Q) of a sample.
 * @param index Index of the sample.
 * @return Imaginary part of the sample.
 * @throws std::out_of_range if index >= signal size.
 */
float IQ::get_q(std::size_t index) const {
	if (index >= getsize()) {
		throw std::out_of_range("IQ index [" + std::to_string(index) + "] out of bounds (size=" + std::to_string(getsize()) + ")");
	}

	return signal_data[index].imag();
}

// --- Utility Functions -------------------------------------------------

/**
 * @brief Get the number of samples in the IQ signal.
 * @return Number of elements in the signal.
 */
std::size_t IQ::getsize(void) const {return signal_size;};

/**
 * @brief Print the IQ signal to stdout.
 */
void IQ::print(void) const {
	std::cout << "IQ signal(size: " << getsize() << ", data : ";
	
	for (std::size_t i = 0; i < getsize(); i++) { 
		std::cout << get_iq(i);		

		if (i != getsize() - 1) {
			std::cout << " ";
		}
	}
	std::cout << ")" << std::endl;
}

/**
 * @brief Zero out the IQ signal.
 */
void IQ::clear(void) {
	for (std::size_t i = 0; i < getsize(); i++) {
		set_iq(i, 0.0, 0.0);
	}
}

/**
 * @brief Append another IQ signal at the end of the current signal.
 * @param other IQ signal to append.
 */
void IQ::append(const IQ& other) {
    std::size_t old_size = getsize();
    
	IQ new_signal(old_size + other.getsize());

    for (std::size_t i = 0; i < old_size; ++i) new_signal.set_iq(i, get_iq(i));

    for (std::size_t i = 0; i < other.getsize(); ++i) new_signal.set_iq(old_size + i, other.get_iq(i));

    *this = std::move(new_signal);
}

/**
 * @brief Copy a part of the signal.
 * @param start Index of the first sample.
 * @param size Number of samples.
 * @throws std::out_of_range if the part is not inside the signal.
 */
IQ IQ::slice(std::size_t start, std::size_t size) const {
	if (start > getsize() || size > getsize() - start) {
		throw std::out_of_range("IQ slice is outside the signal");
	}

	IQ part(size);
	if (size > 0) std::copy(signal_data.get() + start, signal_data.get() + start + size, part.signal_data.get());
	return part;
}
