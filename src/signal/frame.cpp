#include "signal/frame.hpp"

// --- Constructors ---

/**
 * @brief Default constructor. Creates an empty Frame.
 */
Frame::Frame() : frame_size(0), frame_data(nullptr) {}

/**
 * @brief Construct a Frame with a given size.
 * @param size Number of bytes to allocate for the Frame.
 */
Frame::Frame(std::size_t size) : frame_size(size), frame_data(std::make_unique<uint8_t[]>(frame_size)) {}

/**
 * @brief Construct a Frame from a const vector of bytes.
 * @param other Vector of bytes to copy into the Frame.
 */
Frame::Frame(const std::vector<uint8_t>& other) : frame_size(other.size()), frame_data(std::make_unique<uint8_t[]>(frame_size)) {
        std::copy(other.begin(), other.end(), frame_data.get());
}

/**
 * @brief Construct a Frame by moving from a vector of bytes.
 * @param other Vector of bytes to move into the Frame.
 */
Frame::Frame(std::vector<uint8_t>&& other) : frame_size(other.size()), frame_data(std::make_unique<uint8_t[]>(frame_size)) {
       std::move(other.begin(), other.end(), frame_data.get());
}

/**
 * @brief Construct a Frame from a raw pointer and size.
 * @param data Pointer to the byte array.
 * @param size Number of bytes to copy.
 */
Frame::Frame(const uint8_t* data, std::size_t size) : frame_size(size), frame_data(std::make_unique<uint8_t[]>(frame_size)) {
    for (std::size_t i = 0; i < getsize(); i++) {
        frame_data[i] = data[i];
    }
}

/**
 * @brief Move constructor.
 * @param other Frame to move from.
 */
Frame::Frame(Frame&& other) : frame_size(other.frame_size), frame_data(std::move(other.frame_data)) {
        other.frame_size = 0;
}

/**
 * @brief Copy constructor.
 * @param other Frame to copy from.
 */
Frame::Frame(const Frame& other) : frame_size(other.frame_size), frame_data(std::make_unique<uint8_t[]>(other.frame_size)) {
    std::copy(other.frame_data.get(), other.frame_data.get() + frame_size, frame_data.get());
}

/**
 * @brief Destructor.
 */
Frame::~Frame() {}

// --- Operators ---

/**
 * @brief Copy assignment operator.
 * @param other Frame to copy from.
 * @return Reference to this Frame.
 */
Frame& Frame::operator=(const Frame& other) {
    if (this == &other) return *this;

    frame_size = other.getsize();
    frame_data = std::make_unique<uint8_t[]>(frame_size);
    std::copy(other.frame_data.get(), other.frame_data.get() + frame_size, frame_data.get());

    return *this;
}

/**
 * @brief Move assignment operator.
 * @param other Frame to move from.
 * @return Reference to this Frame.
 */
Frame& Frame::operator=(Frame&& other) {
    if (this != &other) {
        frame_size = other.frame_size;
        frame_data = std::move(other.frame_data);
        other.frame_size = 0;
    }

    return *this;
}

/**
 * @brief Assignment operator from a vector of bytes.
 * @param vec Vector to copy from.
 * @return Reference to this Frame.
 */
Frame& Frame::operator=(const std::vector<uint8_t>& vec) {
    frame_size = vec.size();
    frame_data = std::make_unique<uint8_t[]>(frame_size);
    std::copy(vec.begin(), vec.end(), frame_data.get());
    return *this;
}

/**
 * @brief Compare two Frame objects for equality.
 *
 * This operator performs a byte-wise comparison between this Frame
 * and another Frame. If the two Frames do not have the same size,
 * the comparison returns false. Otherwise, each byte is compared in
 * order and the result reflects whether all bytes match.
 *
 * @param other The Frame to compare with this Frame.
 * @return true if both Frames are the same size and contain identical data;
 *         false otherwise.
 */
bool Frame::operator==(const Frame& other) const {

    if (other.getsize() != this->getsize()) {
        return false;
    }

    for (std::size_t i = 0; i < getsize(); i++) {
        if (other.getbyte(i) != this->getbyte(i)) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Compare two Frame objects for inequality.
 *
 * This operator checks whether two Frames are not equal. It relies on
 * the equality operator to determine whether the contents and size of
 * both Frames differ.
 *
 * @param other The Frame to compare with this Frame.
 * @return true if the Frames differ in size or contain different data;
 *         false if they are identical.
 */
bool Frame::operator!=(const Frame& other) const {
    return !(*this == other);
}

/**
 * @brief Indexing operator (non-const) with bounds checking.
 * @param index Byte index.
 * @return Reference to the byte at the given index.
 * @throws std::out_of_range if index >= frame size.
 */
uint8_t& Frame::operator[](std::size_t index) {
    if (index >= getsize()) {
        throw std::out_of_range("Frame index [" + std::to_string(index) + "] out of bounds (size=" + std::to_string(getsize()) + ")");    
    }
    return frame_data[index];
}

/**
 * @brief Indexing operator (const) with bounds checking.
 * @param index Byte index.
 * @return Const reference to the byte at the given index.
 * @throws std::out_of_range if index >= frame size.
 */
const uint8_t& Frame::operator[](std::size_t index) const {
    if (index >= getsize()) {
        throw std::out_of_range("Frame index [" + std::to_string(index) + "] out of bounds (size=" + std::to_string(getsize()) + ")");
    }

    return frame_data[index];
}

/**
 * @brief Bitwise XOR operator between two Frames.
 * @param lhs Left-hand side Frame (copied).
 * @param rhs Right-hand side Frame.
 * @return New Frame containing the XOR of corresponding bytes.
 */
Frame operator^(Frame lhs, const Frame& rhs) {
    std::size_t n = std::min(lhs.getsize(), rhs.getsize());
    Frame result(n);

    for (std::size_t i = 0; i < n; ++i)
        result.setbyte(i, lhs.getbyte(i) ^ rhs.getbyte(i));
    return result;
}

// --- Value Manipulation ---

/**
 * @brief Set the value of a specific byte in the Frame.
 *
 * @param byte_index Zero-based index of the byte to set.
 * @param value New byte value to assign.
 * @throws std::out_of_range if byte_index >= frame size.
 */
void Frame::setbyte(std::size_t index, uint8_t value) {
    if (index >= frame_size) {
        throw std::out_of_range("Can't set value for Frame index. Index [" + std::to_string(index) + "] is out of bounds.");
    }

    frame_data[index] = value;
}

/**
 * @brief Set a specific bit within a byte of the Frame.
 *
 * @param byte_index Zero-based index of the byte containing the bit.
 * @param bit_index Zero-based index of the bit to set (0 = least significant bit).
 * @param value Boolean value to set the bit (true = 1, false = 0).
 * @throws std::out_of_range if byte_index >= frame size or bit_index >= 8.
 *
 */
void Frame::setbit(std::size_t byte_index, std::size_t bit_index, bool value) {
    if (byte_index >= getsize() || bit_index >= 8) {
        throw std::out_of_range("Can't set bit for Frame index. Index [" + std::to_string(byte_index) + "] is out of bounds.");
    }

    uint8_t byte = getbyte(byte_index);

    if (value) {
        byte |= (1 << bit_index);
    } else {
        byte &= (uint8_t)~(1 << bit_index);
    }

    setbyte(byte_index, byte);
}

/**
 * @brief Get the value of a specific byte in the Frame.
 *
 * @param byte_index Zero-based index of the byte to retrieve.
 * @return The byte value at the specified index.
 * @throws std::out_of_range if byte_index >= frame size.
 */
uint8_t Frame::getbyte(std::size_t index) const {
    if (index >= frame_size) {
        throw std::out_of_range("Can't set value for Frame index. Index [" + std::to_string(index) + "] is out of bounds.");
    }

    return frame_data[index];
}

/**
 * @brief Get the value of a specific bit within a byte of the Frame.
 *
 * @param byte_index Zero-based index of the byte containing the bit.
 * @param bit_index Zero-based index of the bit to retrieve (0 = least significant bit).
 * @return Boolean value of the specified bit (true = 1, false = 0).
 * @throws std::out_of_range if byte_index >= frame size or bit_index > 7.
 *
 */
bool Frame::getbit(std::size_t byte_index, std::size_t bit_index) const {
    if (byte_index >= getsize() || bit_index > 7) {
        throw std::out_of_range("Can't get bit for Frame index. Index [" + std::to_string(byte_index) + "] is out of bounds.");
    }

    return (getbyte(byte_index) >> bit_index) & 0x1;
}

uint8_t* Frame::data() {
	return frame_data.get();
}

const uint8_t* Frame::data() const {
	return frame_data.get();
}

// --- Utility Functions ---

/**
 * @brief Get the size of the Frame in bytes.
 * @return Number of bytes in the Frame.
 */
std::size_t Frame::getsize() const {
    return frame_size;
}

/**
 * @brief Print the contents of the Frame to standard output.
 *
 * Displays the frame size and its byte data in hexadecimal format.
 * Example output: `Frame(size: 4, data : 12 ab 00 ff)`
 *
 * @note After printing, the method resets the stream manipulators to
 *       default values (decimal and space fill character).
 */
void Frame::print(void) const {
    std::cout << "Frame(size: " << getsize() << ", data : ";

    for (std::size_t i = 0; i < getsize(); i++) {
        std::cout << std::hex << std::setw(2) << std::setfill('0') << static_cast<int>(getbyte(i));
    
        if (i != getsize() - 1) {
            std::cout << " ";
        }
    }

    std::cout << ")" << std::endl;

    // Reset manipulators
    std::cout << std::dec;           // Reset to decimal
    std::cout << std::setfill(' ');  // Reset fill character to default
}

/**
 * @brief Fill the Frame with random byte values.
 *
 * Each byte in the Frame is assigned a random value in the range [0, 255].
 * 
 */
void Frame::fill_random(void) {
    static std::mt19937 rng(std::random_device{}());
    static std::uniform_int_distribution<int> dist(0, 255);

    for (std::size_t i = 0; i < getsize(); i++) {
        setbyte(i, static_cast<uint8_t>(dist(rng)));
    }
}

/**
 * @brief Fill the Frame with a specific byte value.
 * @param value Byte value to fill all positions.
 */
void Frame::fill(uint8_t value) {
	for (std::size_t i = 0; i < getsize(); i++) {
		setbyte(i, value);
	}
}

/**
 * @brief Read multiple Frames from a binary file, padding the last one to full size.
 *
 * Reads the file sequentially, creating frames of fixed size `frame_size`.
 * If the last chunk of data is smaller than `frame_size`, it is padded with zeros
 * so all frames have the same length.
 *
 * @param filename Path to the file to read.
 * @param frame_size Number of bytes per frame.
 * @param frames Output vector to store read frames.
 * @param full_size Give the last frame the full frame_size instead of getting file bytes
 * @return Total number of bytes actually read from disk (excluding padding).
 */
std::expected<std::size_t, std::string> read_file(const std::string& filename, std::size_t frame_size, Frames& frames, bool full_size) {
    std::ifstream ifs(filename, std::ios::binary);
    if (!ifs.is_open()) {
        std::cerr << "Warning: file '" << filename << "' is empty or could not be read.\n";
        return std::unexpected("Failed to open file: " + filename); // failed to open file
    }

    frames.clear();
    std::size_t total_bytes = 0;

    while (true) {
        Frame frame(frame_size);

        ifs.read(reinterpret_cast<char*>(frame.data()), static_cast<std::streamsize>(frame_size));
        std::streamsize bytes_read = ifs.gcount();

        if (bytes_read == 0) {
            break; // reached EOF
        }

        if (!full_size) {
            // Resize the last frame if it was partially filled
            if (static_cast<std::size_t>(bytes_read) < frame_size) {
                Frame partial_frame(frame.data(), static_cast<std::size_t>(bytes_read));
                frames.push_back(std::move(partial_frame));
                total_bytes += static_cast<std::size_t>(bytes_read);
                break;
            }
        }

        frames.push_back(std::move(frame));
        total_bytes += static_cast<std::size_t>(bytes_read);
    }

    return total_bytes;
}

/**
 * @brief Write a vector of Frames to a binary file.
 *
 * Frames are written sequentially in raw byte form.
 *
 * @param filename Path to the file to write.
 * @param frames Vector of Frames to write.
 * @return Total number of bytes written, 0 if failed.
 */
std::expected<std::size_t, std::string> write_file(const std::string& filename, const Frames& frames) {
    std::ofstream ofs(filename, std::ios::binary);
    if (!ofs) {
        return std::unexpected("Failed to open file: " + filename); // failed to open file
    }

    std::size_t total_bytes = 0;
    for (const auto& frame : frames) {
        ofs.write(reinterpret_cast<const char*>(frame.data()), static_cast<std::streamsize>(frame.getsize()));
        if (!ofs) return 0;
        total_bytes += frame.getsize();
    }

    return total_bytes;
}