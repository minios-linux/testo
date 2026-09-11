
#include "Channel.hpp"
#include <thread>
#include <chrono>

nlohmann::json Channel::receive() {
	uint32_t msg_size;
	while (true) {
		size_t bytes_read = read((uint8_t*)&msg_size, 1);
		if (bytes_read == 0) {
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			continue;
		}
		receive_raw(reinterpret_cast<uint8_t*>(&msg_size) + 1, sizeof(msg_size) - 1);
		break;
	}

	// A stale fragment can survive a host reconnect around a guest-service
	// restart. Never let an arbitrary length wedge the single virtio port.
	constexpr uint32_t max_json_frame = 16u * 1024u * 1024u;
	if (msg_size < 2 || msg_size > max_json_frame) {
		throw std::runtime_error("Invalid guest channel frame length");
	}

	// Every protocol message is a JSON object. Reading and validating the
	// first payload byte before allocating the rest also catches a header
	// shifted by stale bytes from a connection that vanished during restart.
	uint8_t first = 0;
	receive_raw(&first, 1);
	if (first != static_cast<uint8_t>('{')) {
		throw std::runtime_error("Invalid guest channel frame prefix");
	}
	std::string json_str(msg_size, '\0');
	json_str[0] = '{';
	receive_raw(reinterpret_cast<uint8_t*>(&json_str[1]), json_str.size() - 1);

	// spdlog::info("json_str = {}", json_str);

	nlohmann::json result = nlohmann::json::parse(json_str);
	return result;
}

void Channel::send(nlohmann::json response) {
	response["version"] = TESTO_VERSION;
	auto response_str = response.dump();
	uint32_t response_size = (uint32_t)response_str.size();
	send_raw((uint8_t*)&response_size, sizeof(response_size));
	send_raw((uint8_t*)response_str.data(), response_size);
}

void Channel::receive_raw(uint8_t* data, size_t size) {
	size_t already_read = 0;
	while (already_read < size) {
		size_t n = read(&data[already_read], size - already_read);
		if (n == 0) {
			throw std::runtime_error("EOF while reading");
		}
		already_read += n;
	}
}

void Channel::send_raw(uint8_t* data, size_t size) {
	size_t already_send = 0;
	while (already_send < size) {
		size_t n = write(&data[already_send], size - already_send);
		if (n == 0) {
			throw std::runtime_error("EOF while writing");
		}
		already_send += n;
	}
}
