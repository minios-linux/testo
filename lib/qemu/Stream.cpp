
#include "Stream.hpp"
#include <libvirt/virterror.h>
#include <stdexcept>

#include <algorithm>
#include <cstdint>

namespace vir {

Stream::Stream(virStream* handle): handle(handle) {
	if (!handle) {
		throw std::runtime_error(__PRETTY_FUNCTION__);
	}
}

Stream::~Stream() {
	if (handle) {
		virStreamFree(handle);
	}
}

Stream::Stream(Stream&& other): handle(other.handle) {
	other.handle = nullptr;
}

Stream& Stream::operator =(Stream&& other) {
	std::swap(handle, other.handle);
	return *this;
}

size_t Stream::recv_all(uint8_t* buf, size_t size) {
	if (!buf && size) throw std::invalid_argument("Missing stream buffer");
	size_t current_pos = 0;
	while (true) {
		// Probe EOF with a separate byte when the supplied buffer is full.
		// An exact fit is valid; a partial read is not necessarily EOF.
		char extra = 0;
		const size_t remaining = size - current_pos;
		const size_t request = remaining ? std::min<size_t>(remaining, 65536) : 1;
		char* destination = remaining ? reinterpret_cast<char*>(buf + current_pos) : &extra;
		const int bytes_read = virStreamRecv(handle, destination, request);
		if (bytes_read < 0) {
			const char* message = virGetLastErrorMessage();
			throw std::runtime_error(message ? message : "Stream read failed");
		}
		if (!bytes_read) return current_pos;
		if (!remaining || static_cast<size_t>(bytes_read) > request) {
			virStreamAbort(handle);
			throw std::runtime_error("receive: provided buffer size is not enough");
		}
		current_pos += static_cast<size_t>(bytes_read);
	}
}

std::vector<uint8_t> Stream::recv_bounded(size_t max_bytes) {
	std::vector<uint8_t> result;
	uint8_t buffer[65536];
	while (true) {
		const size_t left = max_bytes - result.size();
		const size_t request = left ? std::min(left, sizeof(buffer)) : 1;
		const int n = virStreamRecv(handle, reinterpret_cast<char*>(buffer), request);
		if (n < 0) {
			const char* message = virGetLastErrorMessage();
			throw std::runtime_error(message ? message : "Stream read failed");
		}
		if (!n) return result;
		if (!left || static_cast<size_t>(n) > request) {
			virStreamAbort(handle);
			throw std::runtime_error("Stream exceeds configured byte limit");
		}
		try { result.insert(result.end(), buffer, buffer + n); }
		catch (...) { virStreamAbort(handle); throw; }
	}
}

void Stream::finish() {
	if (virStreamFinish(handle)) {
		throw std::runtime_error(virGetLastErrorMessage());
	}
}

}
