// Exercise the real Stream wrapper with deterministic libvirt test doubles.
#include <qemu/Stream.hpp>
#include <libvirt/virterror.h>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

static std::vector<uint8_t> payload;
static size_t offset = 0;
static size_t fragment = 65536;
static bool read_error = false;
static unsigned aborts = 0;
extern "C" int virStreamRecv(virStreamPtr, char* out, size_t size) {
	if (read_error) return -1;
	const auto n = std::min({size, fragment, payload.size() - offset});
	if (n) std::memcpy(out, payload.data() + offset, n);
	offset += n;
	return static_cast<int>(n);
}
extern "C" int virStreamFree(virStreamPtr) { return 0; }
extern "C" int virStreamFinish(virStreamPtr) { return 0; }
extern "C" int virStreamAbort(virStreamPtr) { ++aborts; return 0; }
extern "C" const char* virGetLastErrorMessage() { return "test read failure"; }

static void check(size_t bytes, size_t capacity, size_t chunk, bool overflow) {
	payload.assign(bytes, 0x5a); offset = 0; fragment = chunk; aborts = 0;
	std::vector<uint8_t> guarded(capacity + 2, 0xa5);
	vir::Stream stream(reinterpret_cast<virStreamPtr>(uintptr_t(1)));
	bool failed = false;
	size_t count = 0;
	try { count = stream.recv_all(guarded.data() + 1, capacity); }
	catch (const std::exception& error) {
		failed = true;
		if (!overflow) throw std::runtime_error(error.what());
	}
	if (guarded.front() != 0xa5 || guarded.back() != 0xa5)
		throw std::runtime_error("buffer boundary overwritten");
	if (failed != overflow) throw std::runtime_error("incorrect overflow result");
	if (!read_error && aborts != (overflow ? 1u : 0u))
		throw std::runtime_error("overflow did not abort exactly once");
	if (!failed) {
		if (count != bytes || !std::equal(payload.begin(), payload.end(), guarded.begin()+1))
			throw std::runtime_error("payload mismatch");
		stream.finish();
	}
}

int main() {
	int failures = 0, cases = 0;
	auto run = [&](const char* name, auto test) {
		++cases;
		try { test(); std::cout << "PASS " << name << '\n'; }
		catch (const std::exception& e) { ++failures; std::cerr << "FAIL " << name << ": " << e.what() << '\n'; }
	};
	run("empty", [] { check(0, 0, 1, false); });
	run("one byte exact fit", [] { check(1, 1, 1, false); });
	run("short fragmented stream", [] { check(19, 32, 1, false); });
	run("one chunk exact fit", [] { check(65536, 65536, 65536, false); });
	run("old chunk exact fit", [] { check(2359312, 2359312, 262144, false); });
	run("1920x1440 inside ten MB", [] { check(8294417, 10000000, 262144, false); });
	run("empty output with extra capacity", [] { check(0, 13, 3, false); });
	run("one byte overflow", [] { check(33, 32, 5, true); });
	run("overflow empty capacity", [] { check(1, 0, 1, true); });
	run("transport error", [] {
		read_error = true;
		try { check(1, 10000000, 1, true); }
		catch (...) { read_error = false; throw; }
		read_error = false;
	});
	run("dynamic stream exact fit", [] {
		payload.assign(8294417,0x5a); offset=0; fragment=17231; aborts=0;
		vir::Stream stream(reinterpret_cast<virStreamPtr>(uintptr_t(1)));
		if (stream.recv_bounded(payload.size())!=payload || aborts) throw std::runtime_error("dynamic payload mismatch");
	});
	run("dynamic empty stream", [] {
		payload.clear(); offset=0; fragment=1;
		vir::Stream stream(reinterpret_cast<virStreamPtr>(uintptr_t(1)));
		if (!stream.recv_bounded(0).empty()) throw std::runtime_error("nonempty result");
	});
	run("dynamic overflow aborts", [] {
		payload.assign(33,0x5a); offset=0; fragment=5; aborts=0;
		vir::Stream stream(reinterpret_cast<virStreamPtr>(uintptr_t(1)));
		bool failed=false;
		try { stream.recv_bounded(32); } catch (const std::runtime_error&) { failed=true; }
		if (!failed || aborts!=1) throw std::runtime_error("overflow not aborted");
	});
	std::cout << cases << " cases, " << failures << " failures\n";
	return failures ? 1 : 0;
}
