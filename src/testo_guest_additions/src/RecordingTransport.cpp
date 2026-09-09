#include "RecordingTransport.hpp"
#include "InputRecorder.hpp"
#include <stdexcept>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <sys/socket.h>
#include <algorithm>

RecordingTransport::RecordingTransport(int descriptor, std::chrono::milliseconds budget):
	fd(descriptor), flags(::fcntl(descriptor, F_GETFL)), timeout(budget) {
	if (flags < 0 || ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
		throw std::runtime_error("Cannot configure recording channel");
}

RecordingTransport::~RecordingTransport() { ::fcntl(fd, F_SETFL, flags); }

void RecordingTransport::transfer(uint8_t* bytes, size_t size, bool writing,
	std::chrono::steady_clock::time_point deadline, size_t& progress) {
	while (size) {
		const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
		if (left <= 0) {
			// A partially consumed frame cannot become an ordinary request.
			// Failed writes must not fall back to a blocking error response.
			if (writing || progress) throw RecordingDisconnected("Recording channel timed out");
			throw std::runtime_error("Recording channel timed out");
		}
		pollfd event{fd, static_cast<short>(writing ? POLLOUT : POLLIN), 0};
		const int rc = ::poll(&event, 1, static_cast<int>(std::min<int64_t>(left, 5000)));
		if (rc < 0 && errno == EINTR) continue;
		if (rc < 0) throw RecordingDisconnected("Cannot poll recording channel");
		if (!rc) continue;
		if (event.revents & (POLLERR | POLLHUP | POLLNVAL))
			throw RecordingDisconnected("Recording peer disconnected");
		ssize_t n;
		if (writing) {
			n = ::send(fd, bytes, size, MSG_NOSIGNAL);
			if (n < 0 && errno == ENOTSOCK) n = ::write(fd, bytes, size);
		} else n = ::read(fd, bytes, size);
		if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
		if (n <= 0) throw RecordingDisconnected("Recording peer disconnected");
		bytes += n;
		size -= static_cast<size_t>(n);
		progress += static_cast<size_t>(n);
	}
}

void RecordingTransport::send(nlohmann::json frame) {
	frame["version"] = TESTO_VERSION;
	std::string text = frame.dump();
	if (text.size() > 65536) throw std::runtime_error("Recording frame is too large");
	uint32_t size = static_cast<uint32_t>(text.size());
	uint8_t prefix[4];
	for (unsigned i = 0; i < 4; ++i) prefix[i] = static_cast<uint8_t>(size >> (8*i));
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	size_t progress = 0;
	transfer(prefix, sizeof(prefix), true, deadline, progress);
	transfer(reinterpret_cast<uint8_t*>(&text[0]), text.size(), true, deadline, progress);
}

void RecordingTransport::ready() {
	const auto deadline = std::chrono::steady_clock::now() + timeout;
	uint8_t prefix[4];
	size_t progress = 0;
	transfer(prefix, sizeof(prefix), false, deadline, progress);
	uint32_t size = 0;
	for (unsigned i = 0; i < 4; ++i) size |= static_cast<uint32_t>(prefix[i]) << (8*i);
	if (!size || size > 65536) throw RecordingDisconnected("Invalid recording acknowledgement length");
	std::string text(size, '\0');
	transfer(reinterpret_cast<uint8_t*>(&text[0]), size, false, deadline, progress);
	const auto frame = nlohmann::json::parse(text);
	if (!frame.is_object() || !frame.count("status") || frame.at("status") != "ready")
		throw std::runtime_error("Expected recording ready acknowledgement");
}
