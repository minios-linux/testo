#pragma once
#ifdef __linux__
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <limits>
#include <poll.h>
#include <sys/socket.h>

namespace desktop_io {
using Clock = std::chrono::steady_clock;
// X11 replies may arrive after a short SO_RCVTIMEO. One absolute deadline
// governs all fragments; EAGAIN is not a disconnected display.
template<class Operation>
bool transfer(int fd, size_t size, short interest, Clock::time_point deadline, Operation operation) {
    if (fd < 0) return false;
    size_t done = 0;
    while (done < size) {
        if (Clock::now() >= deadline) return false;
        const auto count = operation(done, size - done);
        if (count > 0) {
            if (static_cast<size_t>(count) > size - done) return false;
            done += static_cast<size_t>(count);
            continue;
        }
        if (!count) return false;
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) return false;
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (left <= 0) return false;
        pollfd event{fd, interest, 0};
        const int result = ::poll(&event, 1, static_cast<int>(std::min<int64_t>(left, std::numeric_limits<int>::max())));
        if (result < 0 && errno == EINTR) continue;
        if (result < 0 || (event.revents & (POLLERR | POLLNVAL))) return false;
        // A final POLLIN|POLLHUP can still contain a complete reply.
    }
    return true;
}
inline bool receive(int fd, uint8_t* data, size_t size, Clock::time_point deadline) {
    return transfer(fd, size, POLLIN, deadline, [&](size_t offset, size_t count) {
        return ::recv(fd, data + offset, count, MSG_DONTWAIT);
    });
}
inline bool send(int fd, const uint8_t* data, size_t size, Clock::time_point deadline) {
    return transfer(fd, size, POLLOUT, deadline, [&](size_t offset, size_t count) {
        return ::send(fd, data + offset, count, MSG_DONTWAIT | MSG_NOSIGNAL);
    });
}
} // namespace desktop_io
#endif
