/**
 * @file frame.hpp
 * @brief Definition of the Frame class and related utility functions.
 */
#pragma once

#include <expected> // std::expected
#include <memory>   // unique_ptr
#include <vector>   // std::vector
#include <iostream> // ostream, istream, cout
#include <iomanip>  // setw, setfill, hex
#include <fstream>  // file I/O functions
#include <random>
#include <cstring>
#include <span>

/**
 * @class Frame
 * @brief Represents a fixed-size sequence of bytes for frame-based data handling.
 *
 * The Frame class provides an abstraction for a sequence of bytes that can
 * be manipulated at the byte and bit level.
 *
 *
 * @note The class uses std::unique_ptr<uint8_t[]> for internal storage.
 */
class Frame {
    public:
        // --- Constructors ---
        Frame();
        Frame(std::size_t size);
        Frame(const std::vector<uint8_t>& other);
        Frame(std::vector<uint8_t>&& other);
        Frame(const uint8_t* data, std::size_t size);
        Frame(Frame&& other);
        Frame(const Frame& other);
        ~Frame();

        // --- Operators ---

        friend Frame operator^(Frame lhs, const Frame& rhs);

        Frame& operator=(const Frame& other);   // copy assignment
        Frame& operator=(Frame&& other);        // move assignment
        Frame& operator=(const std::vector<uint8_t>& vec);

        bool operator==(const Frame& other) const;
        bool operator!=(const Frame& other) const;

        uint8_t& operator[](std::size_t index);
        const uint8_t& operator[](std::size_t index) const;

        // --- Value Manipulation ---

        void setbyte(std::size_t byte_index, uint8_t value);
        void setbit(std::size_t byte_index, std::size_t bit_index, bool value);

        uint8_t getbyte(std::size_t byte_index) const;
        bool getbit(std::size_t byte_index, std::size_t bit_index) const;

        uint8_t* data();
        const uint8_t* data() const;

        // --- Utility Functions ---

        std::size_t getsize() const;
        void print() const;

        void fill(uint8_t value);
        void fill_random();
    private:
        std::size_t frame_size;
        std::unique_ptr<uint8_t[]> frame_data;
};

typedef std::vector<Frame> Frames;

std::expected<std::size_t, std::string> read_file(const std::string& filename, std::size_t frame_size, Frames& frames, bool full_size = false);
std::expected<std::size_t, std::string> write_file(const std::string& filename, const Frames& frames);
