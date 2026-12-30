#ifdef __linux__
#include "window/base.h"
#include "window/connection.h"
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstring>
#include <poll.h>
#include <stdexcept>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>

namespace gesso::window {

[[noreturn]] static void fail(const std::string &what) {
    throw std::runtime_error(what + ": " + std::strerror(errno));
}

static int milliseconds(double seconds) { return static_cast<int>(std::ceil(std::min(seconds, 1e6) * 1000)); }

Connection::Connection(const std::string &path) {
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    if (path.size() >= sizeof address.sun_path) throw std::runtime_error("the path " + path + " is too long");
    std::memcpy(address.sun_path, path.c_str(), path.size() + 1);
    socket_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (socket_ < 0) fail("cannot create a socket");
    if (connect(socket_, reinterpret_cast<const sockaddr *>(&address), sizeof address)) {
        int error = errno;
        close(socket_);
        errno = error;
        fail("cannot connect to " + path);
    }
    waker_ = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
}

Connection::~Connection() {
    for (int file : files_) close(file);
    if (waker_ >= 0) close(waker_);
    close(socket_);
}

void Connection::wake() {
    const std::uint64_t one = 1;
    [[maybe_unused]] ssize_t n = write(waker_, &one, sizeof one); // fails only if it is awake already
}

int Connection::take_file() {
    if (files_.empty()) return -1;
    int file = files_.front();
    files_.erase(files_.begin());
    return file;
}

void Connection::send(const void *data, std::size_t size) {
    auto *bytes = static_cast<const std::uint8_t *>(data);
    out_.insert(out_.end(), bytes, bytes + size);
}

// The files must arrive together with their message, or before it.
void Connection::send(const void *data, std::size_t size, const std::vector<int> &files) {
    flush();
    iovec part = {const_cast<void *>(data), size};
    const std::size_t bytes = files.size() * sizeof(int);
    alignas(cmsghdr) char control[CMSG_SPACE(4 * sizeof(int))] = {};
    if (files.size() > 4) throw std::runtime_error("too many files for a message");
    msghdr message = {};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = CMSG_SPACE(bytes);
    cmsghdr *header = CMSG_FIRSTHDR(&message);
    header->cmsg_level = SOL_SOCKET;
    header->cmsg_type = SCM_RIGHTS;
    header->cmsg_len = CMSG_LEN(bytes);
    std::memcpy(CMSG_DATA(header), files.data(), bytes);
    ssize_t n;
    do n = sendmsg(socket_, &message, MSG_NOSIGNAL);
    while (n < 0 && errno == EINTR);
    // If this fails, the server has gone: receive() finds out, and why.
    if (n >= 0 && static_cast<std::size_t>(n) < size)
        send(static_cast<const char *>(data) + n, size - static_cast<std::size_t>(n));
}

void Connection::flush() {
    std::size_t done = 0;
    while (done < out_.size()) {
        ssize_t n = ::send(socket_, out_.data() + done, out_.size() - done, MSG_NOSIGNAL);
        if (n >= 0) done += static_cast<std::size_t>(n);
        else if (errno != EINTR) break;
    }
    out_.clear();
}

void Connection::receive(double seconds) {
    in_.erase(in_.begin(), in_.begin() + static_cast<std::ptrdiff_t>(used_));
    used_ = 0;
    pollfd wait[] = {{socket_, POLLIN, 0}, {waker_, POLLIN, 0}};
    if (closed_ || poll(wait, 2, milliseconds(seconds)) <= 0) return;
    if (std::uint64_t count; wait[1].revents && read(waker_, &count, sizeof count) > 0) woken_ = true;
    if (!wait[0].revents) return;

    std::size_t before = in_.size();
    in_.resize(before + 65536);
    iovec part = {in_.data() + before, in_.size() - before};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int) * 28)];
    msghdr message = {};
    message.msg_iov = &part;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof control;
    ssize_t n = recvmsg(socket_, &message, MSG_CMSG_CLOEXEC);
    in_.resize(before + static_cast<std::size_t>(std::max<ssize_t>(n, 0)));
    if (n == 0 || (n < 0 && errno != EINTR && errno != EAGAIN)) closed_ = true;
    if (n <= 0) return;
    for (cmsghdr *h = CMSG_FIRSTHDR(&message); h; h = CMSG_NXTHDR(&message, h))
        if (h->cmsg_level == SOL_SOCKET && h->cmsg_type == SCM_RIGHTS)
            for (std::size_t i = 0; CMSG_LEN((i + 1) * sizeof(int)) <= h->cmsg_len; i++) {
                int file;
                std::memcpy(&file, CMSG_DATA(h) + i * sizeof file, sizeof file);
                files_.push_back(file);
            }
}

void wait_for_any(const std::vector<Base *> &windows, double seconds) {
    std::vector<pollfd> files;
    bool news = false;
    for (Base *w : windows) {
        bool was_ready = w->ready();
        w->look(); // this also sends what is waiting
        news = news || w->pending() || w->ready() != was_ready;
        seconds = std::min(seconds, w->idle_for());
        for (int file : w->files()) files.push_back({file, POLLIN, 0});
    }
    if (!news) poll(files.data(), files.size(), milliseconds(seconds));
}

SharedMemory::SharedMemory(std::size_t size) : size_(size) {
    file_ = memfd_create("gesso", MFD_CLOEXEC);
    if (file_ < 0) fail("cannot create shared memory");
    memory_ = ftruncate(file_, static_cast<off_t>(size)) ? MAP_FAILED
                                                         : mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, file_, 0);
    if (memory_ == MAP_FAILED) {
        int error = errno;
        close(file_);
        errno = error;
        fail("cannot create shared memory");
    }
}

SharedMemory::~SharedMemory() {
    munmap(memory_, size_);
    close(file_);
}

std::string read_pipe(int file) {
    std::string text;
    std::vector<char> part(65536);
    pollfd wait = {file, POLLIN, 0};
    ssize_t n = -1;
    while (poll(&wait, 1, 1000) > 0 && (n = read(file, part.data(), part.size())) > 0)
        text.append(part.data(), static_cast<std::size_t>(n)), n = -1;
    close(file);
    return n == 0 ? text : std::string();
}

void write_pipe(int file, std::string text) {
    std::thread([file, text = std::move(text)] {
        // If the other side has gone, writing must fail, not end the program.
        sigset_t signals;
        sigemptyset(&signals);
        sigaddset(&signals, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &signals, nullptr);
        for (std::size_t done = 0; done < text.size();) {
            ssize_t n = write(file, text.data() + done, text.size() - done);
            if (n > 0) done += static_cast<std::size_t>(n);
            else if (errno != EINTR) break;
        }
        close(file);
    }).detach();
}

} // namespace gesso::window
#endif
