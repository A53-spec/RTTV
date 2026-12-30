#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <sys/types.h>
#include <vector>

/**
 * @class Process
 * @brief Another program running next to this one. We write its input and read its output,
 *        and never wait for it.
 */
class Process {
    public:
        // The first argument is the program. No shell is used.
        // Throws std::runtime_error if it cannot start
        explicit Process(const std::vector<std::string>& arguments);
        ~Process(); // stops the program

        Process(const Process&) = delete;
        Process& operator=(const Process&) = delete;

        // Everything is kept in memory until the program takes it
        void write(const std::vector<uint8_t>& bytes);
        void flush();       // give what is waiting. write() and read() also do it
        void close_input(); // nothing more to write: the program can finish its work
        std::size_t waiting() const { return to_write.size(); } // bytes not taken yet

        // Move what is ready to the end of output, until it holds about max_size bytes
        void read(std::vector<uint8_t>& output, std::size_t max_size);
        bool finished() const { return output_closed; } // nothing more to read, ever
    private:
        pid_t pid = -1;
        int input = -1;
        int output_pipe = -1;
        bool closing = false;
        bool output_closed = false;
        std::vector<uint8_t> to_write;
};
