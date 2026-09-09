#include <catch.hpp>
#include "../../testo_guest_additions/src/RecordingProtocol.hpp"
#include <vector>
#include <stdexcept>

namespace {
struct RecordingFixture {
	std::vector<nlohmann::json> events;
	int acknowledgements = 0;
	RecordingProtocol protocol{
		[this](nlohmann::json event) { events.push_back(std::move(event)); },
		[] { return std::make_pair(-12, 234); },
		[this] { ++acknowledgements; events.push_back({{"ack", true}}); }};
};
}

TEST_CASE("guest recording keyboard events preserve repeats and signed values") {
	RecordingFixture f;
	for (int value: {1, 2, 0}) f.protocol.keyboard(30, value);
	REQUIRE(f.events.size() == 3);
	REQUIRE(f.events[1] == nlohmann::json{
		{"success", true}, {"status", "pending"}, {"type", 0}, {"code", 30}, {"value", 2}});
	REQUIRE_FALSE(f.protocol.stopped());
	REQUIRE(f.acknowledgements == 0);
}

TEST_CASE("guest recording left click waits for screenshot before button delivery") {
	RecordingFixture f;
	f.protocol.button(272, 1);
	f.protocol.button(272, 0);
	REQUIRE(f.events.size() == 6);
	REQUIRE(f.events[0] == nlohmann::json{
		{"success", true}, {"status", "match"}, {"x", -12}, {"y", 234}});
	REQUIRE(f.events[1].at("ack") == true);
	REQUIRE(f.events[2].at("type") == 1);
	REQUIRE(f.events[2].at("value") == 1);
	REQUIRE(f.events[5].at("value") == 0);
	REQUIRE(f.acknowledgements == 2);
}

TEST_CASE("guest recording other buttons use moves and wheel needs no acknowledgement") {
	RecordingFixture f;
	f.protocol.button(273, 1);
	f.protocol.button(274, 0);
	f.protocol.wheel(8, -1);
	f.protocol.wheel(6, 1);
	REQUIRE(f.events.size() == 6);
	REQUIRE(f.events[0].at("status") == "move");
	REQUIRE(f.events[2].at("status") == "move");
	REQUIRE(f.events[4].at("value") == -1);
	REQUIRE(f.events[5].at("code") == 6);
	REQUIRE(f.acknowledgements == 0);
}

TEST_CASE("guest recording stops on either modifier side and handles a short chord") {
	for (uint16_t ctrl: {29, 97}) for (uint16_t meta: {125, 126}) {
		RecordingFixture f;
		f.protocol.keyboard(ctrl, 1);
		f.protocol.keyboard(meta, 1);
		REQUIRE_FALSE(f.protocol.stopped());
		f.protocol.keyboard(25, 1);
		REQUIRE(f.protocol.stopped());
		f.protocol.keyboard(ctrl, 2);
		REQUIRE(f.protocol.stopped());
		f.protocol.finish();
		REQUIRE(f.events.back() == nlohmann::json{{"success", true}, {"status", "finished"}});
		f.protocol.keyboard(25, 0);
		REQUIRE_FALSE(f.protocol.stopped());
	}
}

TEST_CASE("releasing one control key does not clear another held control") {
	RecordingFixture f;
	for (uint16_t code: {29, 97, 125, 25}) f.protocol.keyboard(code, 1);
	f.protocol.keyboard(29, 0);
	REQUIRE(f.protocol.stopped());
	f.protocol.keyboard(97, 0);
	REQUIRE_FALSE(f.protocol.stopped());
}

TEST_CASE("failed recording acknowledgement never delivers a click") {
	std::vector<nlohmann::json> events;
	RecordingProtocol protocol([&](nlohmann::json event) { events.push_back(event); },
		[] { return std::make_pair(10, 20); }, [] { throw std::runtime_error("lost peer"); });
	REQUIRE_THROWS_WITH(protocol.button(272, 1), "lost peer");
	REQUIRE(events.size() == 1);
	REQUIRE(events.front().at("status") == "match");
}

#ifdef __linux__
#include "../../testo_guest_additions/src/RecordingTransport.hpp"
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#include <thread>

namespace {
struct RecordingSocketPair {
	int fds[2];
	RecordingSocketPair() { if (::socketpair(AF_UNIX, SOCK_STREAM, 0, fds)) throw std::runtime_error("socketpair"); }
	~RecordingSocketPair() { for (int fd: fds) if (fd >= 0) ::close(fd); }
	void queue(const std::string& data) {
		uint32_t size = data.size();
		unsigned char prefix[4];
		for (unsigned i=0; i<4; ++i) prefix[i] = static_cast<unsigned char>(size >> (8*i));
		REQUIRE(::write(fds[1], prefix, 4) == 4);
		REQUIRE(::write(fds[1], data.data(), data.size()) == static_cast<ssize_t>(data.size()));
	}
};
}

TEST_CASE("recording transport acknowledges ready and restores descriptor flags") {
	RecordingSocketPair pair;
	const int flags = ::fcntl(pair.fds[0], F_GETFL);
	{
		RecordingTransport transport(pair.fds[0]);
		pair.queue(R"({"status":"ready"})");
		REQUIRE_NOTHROW(transport.ready());
		REQUIRE((::fcntl(pair.fds[0], F_GETFL) & O_NONBLOCK) != 0);
	}
	REQUIRE(::fcntl(pair.fds[0], F_GETFL) == flags);
}

TEST_CASE("recording transport rejects malformed acknowledgements") {
	for (const auto& text: {R"({"method":"check_avaliable"})", R"({"status":"cancel"})", "[]", "{"}) {
		RecordingSocketPair pair;
		RecordingTransport transport(pair.fds[0]);
		pair.queue(text);
		REQUIRE_THROWS(transport.ready());
	}
}

TEST_CASE("recording transport bounds truncated acknowledgement waits") {
	RecordingSocketPair pair;
	RecordingTransport transport(pair.fds[0], std::chrono::milliseconds(30));
	const char prefix = 20;
	REQUIRE(::write(pair.fds[1], &prefix, 1) == 1);
	const auto start = std::chrono::steady_clock::now();
	REQUIRE_THROWS_WITH(transport.ready(), "Recording channel timed out");
	REQUIRE(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
}

TEST_CASE("recording transport rejects oversized frames without allocation") {
	RecordingSocketPair pair;
	RecordingTransport transport(pair.fds[0]);
	const unsigned char prefix[4]{255,255,255,255};
	REQUIRE(::write(pair.fds[1], prefix, 4) == 4);
	REQUIRE_THROWS_WITH(transport.ready(), "Invalid recording acknowledgement length");
}

TEST_CASE("recording transport handles a disconnected peer without SIGPIPE") {
	RecordingSocketPair pair;
	RecordingTransport transport(pair.fds[0]);
	::close(pair.fds[1]); pair.fds[1] = -1;
	REQUIRE_THROWS_WITH(transport.send({{"status", "finished"}}), "Recording peer disconnected");
	REQUIRE_THROWS_WITH(transport.ready(), "Recording peer disconnected");
}
#endif

#ifdef __linux__
#include "../../testo_guest_additions/src/InputRecorder.hpp"
TEST_CASE("recording write timeout discards the unsynchronized connection") {
	RecordingSocketPair pair;
	RecordingTransport transport(pair.fds[0], std::chrono::milliseconds(30));
	char bytes[4096]{};
	while (::send(pair.fds[0], bytes, sizeof(bytes), MSG_NOSIGNAL) > 0) {}
	REQUIRE((errno == EAGAIN || errno == EWOULDBLOCK));
	REQUIRE_THROWS_AS(transport.send({{"status", "finished"}}), RecordingDisconnected);
}

TEST_CASE("partial recording acknowledgement timeout discards the connection") {
	RecordingSocketPair pair;
	RecordingTransport transport(pair.fds[0], std::chrono::milliseconds(30));
	const char prefix = 20;
	REQUIRE(::write(pair.fds[1], &prefix, 1) == 1);
	REQUIRE_THROWS_AS(transport.ready(), RecordingDisconnected);
}
#endif

#ifdef __linux__
#include "../../testo_guest_additions/src/InputRecorder.hpp"

TEST_CASE("partial recording acknowledgements require a transport reset") {
	for (const std::string partial: {std::string(1, char(20)),
		std::string("\x14\0\0\0{", 5)}) {
		RecordingSocketPair pair;
		RecordingTransport transport(pair.fds[0], std::chrono::milliseconds(30));
		REQUIRE(::write(pair.fds[1], partial.data(), partial.size()) ==
			static_cast<ssize_t>(partial.size()));
		REQUIRE_THROWS_AS(transport.ready(), RecordingDisconnected);
	}
}

TEST_CASE("invalid recording lengths require a transport reset") {
	for (const uint32_t size: {0u, 65537u, 0xffffffffu}) {
		RecordingSocketPair pair;
		RecordingTransport transport(pair.fds[0]);
		unsigned char prefix[4];
		for (unsigned i = 0; i < 4; ++i) prefix[i] = static_cast<unsigned char>(size >> (8*i));
		REQUIRE(::write(pair.fds[1], prefix, 4) == 4);
		REQUIRE_THROWS_AS(transport.ready(), RecordingDisconnected);
	}
}

TEST_CASE("recording write backpressure is bounded and requires reset") {
	RecordingSocketPair pair;
	const int small_buffer = 1024;
	REQUIRE(::setsockopt(pair.fds[0], SOL_SOCKET, SO_SNDBUF,
		&small_buffer, sizeof(small_buffer)) == 0);
	RecordingTransport transport(pair.fds[0], std::chrono::milliseconds(30));
	const auto begin = std::chrono::steady_clock::now();
	REQUIRE_THROWS_AS(transport.send({{"payload", std::string(32000, 'x')}}), RecordingDisconnected);
	REQUIRE(std::chrono::steady_clock::now() - begin < std::chrono::seconds(1));
}

#include <future>
TEST_CASE("recording acknowledgement can arrive one byte at a time") {
	RecordingSocketPair pair;
	RecordingTransport transport(pair.fds[0], std::chrono::seconds(2));
	const std::string json = R"({"status":"ready"})";
	std::string bytes(4, '\0'); bytes[0] = static_cast<char>(json.size()); bytes += json;
	auto writer = std::async(std::launch::async, [&] {
		for (const char byte: bytes) {
			if (::write(pair.fds[1], &byte, 1) != 1) return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	});
	REQUIRE_NOTHROW(transport.ready());
	REQUIRE(writer.get());
}
#endif
