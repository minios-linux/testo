
#pragma once

#include <libvirt/libvirt.h>
#include <vector>
#include <stdint.h>

namespace vir {

struct Stream {
	Stream() = default;
	Stream(virStream* handle);
	~Stream();

	Stream(const Stream&) = delete;
	Stream& operator=(const Stream&) = delete;

	Stream(Stream&&);
	Stream& operator=(Stream&&);

	// Read through EOF without exceeding the supplied capacity; exact fit is valid.
	// Overflow aborts the libvirt transfer before throwing.
	size_t recv_all(uint8_t* buf, size_t size);
	// Grow only as bytes arrive, never beyond max_bytes.
	std::vector<uint8_t> recv_bounded(size_t max_bytes);
	void finish();

	::virStream* handle = nullptr;
};

}
