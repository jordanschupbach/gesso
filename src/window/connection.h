// What Wayland and X11 are made of: a local socket that also carries file
// descriptors, and memory that is shared with the display server.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace gesso::window {

class Connection {
public:
    explicit Connection(const std::string &path); // throws std::runtime_error
    ~Connection();
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;

    void send(const void *data, std::size_t size); // later, with flush()
    void send(const void *data, std::size_t size, const std::vector<int> &files);
    void flush();

    // Adds what arrives to data(), after waiting at most this long for it.
    void receive(double seconds);
    const std::uint8_t *data() const { return in_.data() + used_; }
    std::size_t size() const { return in_.size() - used_; }
    void consume(std::size_t n) { used_ += n; }
    int take_file(); // the first one that arrived, for the caller to close, or -1
    bool closed() const { return closed_; } // by the server

    void wake(); // makes receive() return; from any thread
    bool take_woken() { return std::exchange(woken_, false); }
    int socket() const { return socket_; }
    int waker() const { return waker_; }

private:
    int socket_, waker_;
    bool closed_ = false, woken_ = false;
    std::vector<std::uint8_t> in_, out_;
    std::vector<int> files_;
    std::size_t used_ = 0; // of in_
};

class SharedMemory {
public:
    explicit SharedMemory(std::size_t size); // throws std::runtime_error
    ~SharedMemory();
    SharedMemory(const SharedMemory &) = delete;
    SharedMemory &operator=(const SharedMemory &) = delete;
    int file() const { return file_; }
    std::uint32_t *pixels() const { return static_cast<std::uint32_t *>(memory_); }

private:
    std::size_t size_;
    int file_;
    void *memory_;
};

// Pipes, through which programs hand each other the clipboard. Both close the file.
std::string read_pipe(int file);             // nothing if the other side stops for a second
void write_pipe(int file, std::string text); // in the background, as the other side may be slow

} // namespace gesso::window
