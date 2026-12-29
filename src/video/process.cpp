#include "video/process.hpp"

#include <array>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <stdexcept>

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

Process::Process(const std::vector<std::string>& arguments) {
    // Writing to a stopped program must give an error, not kill this one
    std::signal(SIGPIPE, SIG_IGN);

    // Each pipe has a side to read [0] and a side to write [1]
    int in[2];
    int out[2];
    if (pipe2(in, O_CLOEXEC) != 0) throw std::runtime_error("Cannot create a pipe");
    if (pipe2(out, O_CLOEXEC) != 0) {
        close(in[0]);
        close(in[1]);
        throw std::runtime_error("Cannot create a pipe");
    }

    std::vector<char*> argv;
    for (const std::string& argument : arguments) argv.push_back(const_cast<char*>(argument.c_str()));
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, in[0], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    const int error = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);

    close(in[0]);
    close(out[1]);
    input = in[1];
    output_pipe = out[0];

    if (error != 0) {
        close(input);
        close(output_pipe);
        throw std::runtime_error("Cannot start " + arguments[0] + ": " + std::strerror(error));
    }

    fcntl(input, F_SETFL, O_NONBLOCK);
    fcntl(output_pipe, F_SETFL, O_NONBLOCK);
}

Process::~Process() {
    kill(pid, SIGKILL);
    waitpid(pid, nullptr, 0);
    if (input >= 0) close(input);
    close(output_pipe);
}

void Process::write(const std::vector<uint8_t>& bytes) {
    if (input < 0 || closing) return;
    to_write.insert(to_write.end(), bytes.begin(), bytes.end());
    flush();
}

void Process::close_input() {
    closing = true;
    flush();
}

void Process::flush() {
    std::size_t done = 0;

    while (input >= 0 && done < to_write.size()) {
        const ssize_t count = ::write(input, to_write.data() + done, to_write.size() - done);
        if (count > 0) {
            done += static_cast<std::size_t>(count);
        } else if (errno == EAGAIN) {
            break; // the pipe is full, continue later
        } else if (errno != EINTR) {
            close(input); // the program stopped
            input = -1;
            done = to_write.size();
        }
    }
    to_write.erase(to_write.begin(), to_write.begin() + static_cast<std::ptrdiff_t>(done));

    if (closing && to_write.empty() && input >= 0) {
        close(input);
        input = -1;
    }
}

void Process::read(std::vector<uint8_t>& output, std::size_t max_size) {
    flush();

    std::array<uint8_t, 65536> buffer;
    while (!output_closed && output.size() < max_size) {
        const ssize_t count = ::read(output_pipe, buffer.data(), buffer.size());
        if (count > 0) output.insert(output.end(), buffer.begin(), buffer.begin() + count);
        else if (count < 0 && errno == EAGAIN) break;
        else if (count == 0 || errno != EINTR) output_closed = true;
    }
}
