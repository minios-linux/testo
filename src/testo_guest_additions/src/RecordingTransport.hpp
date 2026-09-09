#pragma once
#include <chrono>
#include <nlohmann/json.hpp>

// A bounded recording exchange, separate from ordinary blocking GA commands.
class RecordingTransport {
public:
	explicit RecordingTransport(int fd, std::chrono::milliseconds timeout = std::chrono::seconds(30));
	~RecordingTransport();
	RecordingTransport(const RecordingTransport&) = delete;
	RecordingTransport& operator=(const RecordingTransport&) = delete;
	void send(nlohmann::json frame);
	void ready();
private:
	void transfer(uint8_t* bytes, size_t size, bool writing,
		std::chrono::steady_clock::time_point deadline, size_t& progress);
	int fd;
	int flags;
	std::chrono::milliseconds timeout;
};
