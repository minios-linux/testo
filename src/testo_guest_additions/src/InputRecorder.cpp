#include "InputRecorder.hpp"
#include "Channel.hpp"
#include "RecordingProtocol.hpp"
#include "ActiveWindow.hpp"
#include <stdexcept>

#ifdef __linux__
#include "RecordingTransport.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <map>
#include <memory>
#include <poll.h>
#include <set>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <thread>
#include <unistd.h>
#include <vector>
#include <spdlog/spdlog.h>

namespace {
using Clock = std::chrono::steady_clock;
using KeyBits = std::array<unsigned char, (KEY_MAX / 8) + 1>;
template<size_t N> bool bit(const std::array<unsigned char, N>& bits, unsigned code) {
	return code / 8 < N && (bits[code / 8] & (1u << (code % 8)));
}
void require_ioctl(int fd, unsigned long request, int value) {
	if (::ioctl(fd, request, value) < 0) throw std::runtime_error("Cannot configure recording input relay");
}

struct Device {
	int fd = -1;
	int relay = -1;
	bool pointer = false;
	bool grabbed = false;
	bool seeded = false;
	KeyBits keys{};
	ino_t inode = 0;
	dev_t rdev = 0;
	std::set<uint16_t> down;
	Device() = default;
	Device(const Device&) = delete;
	Device& operator=(const Device&) = delete;
	~Device() {
		// Release keys before removing the virtual device, on every exit path.
		if (relay >= 0) {
			for (auto code: down) {
				input_event release{}; release.type = EV_KEY; release.code = code;
				(void)::write(relay, &release, sizeof(release));
			}
			input_event sync{}; sync.type = EV_SYN; sync.code = SYN_REPORT;
			(void)::write(relay, &sync, sizeof(sync));
		}
		if (grabbed) (void)::ioctl(fd, EVIOCGRAB, 0);
		if (relay >= 0) { (void)::ioctl(relay, UI_DEV_DESTROY); ::close(relay); }
		if (fd >= 0) ::close(fd);
	}
	void forward(const input_event& event) {
		if (relay < 0) return;
		ssize_t count;
		do { count = ::write(relay, &event, sizeof(event)); } while (count < 0 && errno == EINTR);
		if (count != sizeof(event)) throw std::runtime_error("Cannot forward recorded pointer input");
	}
	void seed_absolute_position() {
		if (seeded) return;
		seeded = true;
		for (uint16_t code: {ABS_X, ABS_Y}) {
			input_absinfo axis{};
			if (::ioctl(fd, EVIOCGABS(code), &axis) < 0 || axis.minimum >= axis.maximum) continue;
			input_event event{}; event.type = EV_ABS; event.code = code;
			// A new relay has no desktop position yet. Force an initial sample
			// even when the physical absolute coordinates have not changed.
			event.value = axis.value == axis.minimum ? axis.maximum : axis.minimum;
			forward(event);
			event.value = axis.value;
			forward(event);
		}
		sync();
	}
	void sync() {
		input_event event{}; event.type = EV_SYN; event.code = SYN_REPORT;
		forward(event);
	}
};

void create_relay(Device& device, const KeyBits& keys) {
	device.relay = ::open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (device.relay < 0) device.relay = ::open("/dev/input/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
	if (device.relay < 0) throw std::runtime_error("Pointer recording requires /dev/uinput");
	require_ioctl(device.relay, UI_SET_EVBIT, EV_KEY);
	for (unsigned code = BTN_MOUSE; code <= BTN_TASK; ++code)
		if (bit(keys, code)) require_ioctl(device.relay, UI_SET_KEYBIT, code);
	std::array<unsigned char, (REL_MAX / 8) + 1> relative{};
	if (::ioctl(device.fd, EVIOCGBIT(EV_REL, relative.size()), relative.data()) < 0)
		throw std::runtime_error("Cannot read pointer relative capabilities");
	for (unsigned code = 0; code <= REL_MAX; ++code) if (bit(relative, code)) {
		require_ioctl(device.relay, UI_SET_EVBIT, EV_REL);
		require_ioctl(device.relay, UI_SET_RELBIT, code);
	}
	std::array<unsigned char, (ABS_MAX / 8) + 1> absolute{};
	if (::ioctl(device.fd, EVIOCGBIT(EV_ABS, absolute.size()), absolute.data()) < 0)
		throw std::runtime_error("Cannot read pointer absolute capabilities");
	for (unsigned code = 0; code <= ABS_MAX; ++code) if (bit(absolute, code)) {
		uinput_abs_setup axis{}; axis.code = code;
		if (::ioctl(device.fd, EVIOCGABS(code), &axis.absinfo) < 0)
			throw std::runtime_error("Cannot read pointer absolute range");
		require_ioctl(device.relay, UI_SET_EVBIT, EV_ABS);
		require_ioctl(device.relay, UI_SET_ABSBIT, code);
		if (::ioctl(device.relay, UI_ABS_SETUP, &axis) < 0)
			throw std::runtime_error("Cannot configure pointer absolute range");
	}
	std::array<unsigned char, (INPUT_PROP_MAX / 8) + 1> properties{};
	if (::ioctl(device.fd, EVIOCGPROP(properties.size()), properties.data()) >= 0)
		for (unsigned prop = 0; prop <= INPUT_PROP_MAX; ++prop)
			if (bit(properties, prop)) require_ioctl(device.relay, UI_SET_PROPBIT, prop);
	uinput_setup setup{};
	if (::ioctl(device.fd, EVIOCGID, &setup.id) < 0)
		throw std::runtime_error("Cannot read pointer device identity");
	std::strcpy(setup.name, "testo-record-relay");
	if (::ioctl(device.relay, UI_DEV_SETUP, &setup) < 0 || ::ioctl(device.relay, UI_DEV_CREATE) < 0)
		throw std::runtime_error("Cannot create recording input relay");
	// Keep the original pointer usable while the desktop discovers the relay.
	std::this_thread::sleep_for(std::chrono::milliseconds(250));
	KeyBits pressed{};
	if (::ioctl(device.fd, EVIOCGKEY(pressed.size()), pressed.data()) < 0)
		throw std::runtime_error("Cannot read pointer button state");
	for (unsigned code = BTN_MOUSE; code <= BTN_TASK; ++code)
		if (bit(pressed, code)) throw std::runtime_error("Release pointer buttons before recording");
	if (::ioctl(device.fd, EVIOCGRAB, 1) < 0)
		throw std::runtime_error("Cannot acquire pointer for recording");
	device.grabbed = true;
}

std::unique_ptr<Device> open_device(const std::string& path) {
	auto device = std::make_unique<Device>();
	device->fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (device->fd < 0) return {};
	struct stat st{};
	if (::fstat(device->fd, &st) < 0 || !S_ISCHR(st.st_mode)) return {};
	device->inode = st.st_ino; device->rdev = st.st_rdev;
	char name[256]{};
	if (::ioctl(device->fd, EVIOCGNAME(sizeof(name) - 1), name) < 0) return {};
	if (std::strncmp(name, "testo-record-relay", 18) == 0 || std::strcmp(name, "evrelay-uinput") == 0) return {};
	KeyBits keys{};
	std::array<unsigned char, (ABS_MAX / 8) + 1> absolute{};
	std::array<unsigned char, (REL_MAX / 8) + 1> relative{};
	if (::ioctl(device->fd, EVIOCGBIT(EV_KEY, keys.size()), keys.data()) < 0) return {};
	(void)::ioctl(device->fd, EVIOCGBIT(EV_ABS, absolute.size()), absolute.data());
	(void)::ioctl(device->fd, EVIOCGBIT(EV_REL, relative.size()), relative.data());
	device->pointer = bit(keys, BTN_LEFT) && !bit(keys, BTN_TOUCH) && !bit(absolute, ABS_MT_SLOT) &&
		((bit(absolute, ABS_X) && bit(absolute, ABS_Y)) || (bit(relative, REL_X) && bit(relative, REL_Y)));
	const bool keyboard = bit(keys, KEY_A) && bit(keys, KEY_Z);
	if (!device->pointer && !keyboard) return {};
	device->keys = keys;
	return device;
}

using Devices = std::map<std::string, std::unique_ptr<Device>>;
void scan_devices(Devices& devices) {
	DIR* raw = ::opendir("/dev/input");
	if (!raw) throw std::runtime_error("Cannot open /dev/input for recording");
	std::unique_ptr<DIR, int(*)(DIR*)> dir(raw, ::closedir);
	while (auto* entry = ::readdir(raw)) {
		std::string name(entry->d_name);
		if (name.compare(0, 5, "event") != 0 || name.size() == 5 ||
			name.find_first_not_of("0123456789", 5) != std::string::npos) continue;
		const std::string path = "/dev/input/" + name;
		if (devices.count(path) || devices.size() >= 64) continue;
		auto device = open_device(path);
		if (device) {
			spdlog::info("Recording input device {}", path);
			devices.emplace(path, std::move(device));
		}
	}
	// Open all sources before desktop discovery delays, so early keyboard
	// events remain buffered rather than being missed during relay setup.
	for (auto& item: devices)
		if (item.second->pointer && item.second->relay < 0) create_relay(*item.second, item.second->keys);
}

void process_event(Device& device, const input_event& event, RecordingProtocol& protocol) {
	if (event.type == EV_SYN && event.code == SYN_DROPPED)
		throw std::runtime_error("Input recording overflow; restart recording to resynchronize");
	if (!device.pointer) {
		if (event.type == EV_KEY && event.code < BTN_MISC) {
			if (event.value == 1) device.down.insert(event.code);
			else if (!event.value) device.down.erase(event.code);
			protocol.keyboard(event.code, event.value);
		}
		return;
	}
	device.seed_absolute_position();
	if (event.type == EV_KEY && event.code >= BTN_MOUSE && event.code <= BTN_TASK) {
		device.sync();
		// Let the display consume already-relayed motion before QueryPointer.
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
		protocol.button(event.code, event.value);
		device.forward(event);
		if (event.value == 1) device.down.insert(event.code);
		else if (!event.value) device.down.erase(event.code);
	} else if (event.type == EV_REL || event.type == EV_ABS || event.type == EV_SYN) {
		if (event.type == EV_REL && (event.code == REL_WHEEL || event.code == REL_HWHEEL))
			protocol.wheel(event.code, event.value);
		device.forward(event);
	}
}
} // namespace

void record_input(Channel& channel) {
	const int fd = channel.recording_fd();
	if (fd < 0) throw std::runtime_error("Input recording requires a Linux QEMU host channel");
	RecordingTransport transport(fd);
	RecordingProtocol protocol([&](nlohmann::json frame) { transport.send(std::move(frame)); }, [] {
		int32_t x = 0, y = 0;
		if (!get_pointer_position(x, y)) throw std::runtime_error("Pointer recording requires a usable X11 session");
		return std::make_pair(x, y);
	}, [&] { transport.ready(); });
	Devices devices;
	scan_devices(devices);
	if (devices.empty()) throw std::runtime_error("No supported input devices for recording");
	auto rescan = Clock::now() + std::chrono::milliseconds(500);
	while (!protocol.stopped()) {
		if (Clock::now() >= rescan) {
			scan_devices(devices);
			rescan = Clock::now() + std::chrono::milliseconds(500);
		}
		// Do not consume ordinary commands queued during the recording session.
		std::vector<pollfd> events{{fd, 0, 0}};
		std::vector<std::string> paths;
		for (const auto& item: devices) { events.push_back({item.second->fd, POLLIN, 0}); paths.push_back(item.first); }
		const int rc = ::poll(events.data(), events.size(), 100);
		if (rc < 0 && errno == EINTR) continue;
		if (rc < 0) throw std::runtime_error("Cannot poll recording devices");
		if (events[0].revents & (POLLERR | POLLNVAL))
			throw RecordingDisconnected("Recording channel failed");
		if (events[0].revents & POLLHUP)
			throw RecordingPeerClosed("Recording peer disconnected");
		for (size_t i = 1; i < events.size() && !protocol.stopped(); ++i) {
			if (!events[i].revents) continue;
			auto& device = *devices.at(paths[i-1]);
			bool removed = events[i].revents & (POLLHUP | POLLERR | POLLNVAL);
			for (unsigned batch = 0; !removed && batch < 128 && !protocol.stopped(); ++batch) {
				input_event buffer[32];
				const auto count = ::read(device.fd, buffer, sizeof(buffer));
				if (count < 0 && (errno == EAGAIN || errno == EINTR)) break;
				if (!count || (count < 0 && errno == ENODEV)) { removed = true; break; }
				if (count < 0 || count % sizeof(input_event)) throw std::runtime_error("Cannot read recording input event");
				for (size_t n = 0; n < static_cast<size_t>(count) / sizeof(input_event) && !protocol.stopped(); ++n)
					process_event(device, buffer[n], protocol);
			}
			if (removed) {
				for (auto code: device.down) {
					if (!device.pointer) protocol.keyboard(code, 0);
					else transport.send({{"success", true}, {"status", "pending"}, {"type", 1}, {"code", code}, {"value", 0}});
				}
				devices.erase(paths[i-1]);
			}
		}
	}
	devices.clear(); // All grabs and relays are released before finished.
	protocol.finish();
}
#else
void record_input(Channel&) {
	throw std::runtime_error("Input recording requires a Linux QEMU host channel");
}
#endif
