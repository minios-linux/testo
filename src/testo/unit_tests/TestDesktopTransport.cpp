#include "../../testo_guest_additions/src/ActiveWindow.hpp"
#ifdef __linux__
#include <catch.hpp>
#include "../../testo_guest_additions/src/DesktopTransport.hpp"
#include <future>
#include <thread>
#include <vector>
#include <unistd.h>
using namespace std::chrono_literals;
namespace {
struct DesktopPair {
    int fd[2];
    DesktopPair() {
        if (::socketpair(AF_UNIX, SOCK_STREAM, 0, fd)) throw std::runtime_error("socketpair failed");
    }
    ~DesktopPair() { for (int n: fd) if (n >= 0) ::close(n); }
};
}
TEST_CASE("desktop reply may arrive after a short socket timeout") {
    DesktopPair pair;
    timeval timeout{0, 50000};
    REQUIRE(::setsockopt(pair.fd[0], SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0);
    auto server = std::async(std::launch::async, [&] {
        std::this_thread::sleep_for(350ms);
        const uint8_t value = 73;
        return ::send(pair.fd[1], &value, 1, MSG_NOSIGNAL);
    });
    uint8_t value = 0;
    REQUIRE(desktop_io::receive(pair.fd[0], &value, 1, desktop_io::Clock::now()+2s));
    REQUIRE(server.get() == 1);
    REQUIRE(value == 73);
}
TEST_CASE("desktop reads honor one deadline for incomplete replies") {
    DesktopPair pair;
    const uint8_t initial = 3;
    REQUIRE(::send(pair.fd[1], &initial, 1, MSG_NOSIGNAL) == 1);
    uint8_t reply[2]{};
    const auto before = desktop_io::Clock::now();
    REQUIRE_FALSE(desktop_io::receive(pair.fd[0], reply, 2, before+40ms));
    REQUIRE(desktop_io::Clock::now()-before < 1s);
}
TEST_CASE("desktop receives buffered final bytes after peer close") {
    DesktopPair pair;
    const uint8_t sent[3]{1,2,3};
    REQUIRE(::send(pair.fd[1], sent, sizeof(sent), MSG_NOSIGNAL) == 3);
    ::close(pair.fd[1]); pair.fd[1] = -1;
    uint8_t reply[3]{};
    REQUIRE(desktop_io::receive(pair.fd[0], reply, 3, desktop_io::Clock::now()+1s));
    REQUIRE(std::equal(std::begin(sent), std::end(sent), std::begin(reply)));
    REQUIRE_FALSE(desktop_io::receive(pair.fd[0], reply, 1, desktop_io::Clock::now()+1s));
}
TEST_CASE("desktop disconnected writes cannot raise SIGPIPE") {
    DesktopPair pair;
    ::close(pair.fd[1]); pair.fd[1] = -1;
    const uint8_t value = 0;
    REQUIRE_FALSE(desktop_io::send(pair.fd[0], &value, 1, desktop_io::Clock::now()+1s));
    REQUIRE_FALSE(desktop_io::send(-1, &value, 1, desktop_io::Clock::now()+1s));
}
TEST_CASE("desktop writes survive backpressure without changing descriptor mode") {
    DesktopPair pair;
    const int capacity = 4096;
    REQUIRE(::setsockopt(pair.fd[0], SOL_SOCKET, SO_SNDBUF, &capacity, sizeof(capacity)) == 0);
    const std::vector<uint8_t> payload(1024*1024, 0x39);
    auto receiver = std::async(std::launch::async, [&] {
        std::this_thread::sleep_for(50ms);
        std::vector<uint8_t> reply(payload.size());
        return desktop_io::receive(pair.fd[1], reply.data(), reply.size(), desktop_io::Clock::now()+2s) && reply == payload;
    });
    REQUIRE(desktop_io::send(pair.fd[0], payload.data(), payload.size(), desktop_io::Clock::now()+2s));
    REQUIRE(receiver.get());
}
#endif
