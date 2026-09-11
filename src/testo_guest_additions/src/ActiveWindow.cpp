#include "ActiveWindow.hpp"

#ifdef __linux__
#include "DesktopTransport.hpp"
#include <optional>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <fcntl.h>
#include <sys/stat.h>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <glob.h>
#include <iterator>
#include <set>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#include <vector>

namespace {
using DesktopClock = std::chrono::steady_clock;
thread_local DesktopClock::time_point desktop_deadline;

struct SessionCandidate {
	std::string display_number;
	std::string xauthority;
};
// Cache only the verified session paths, never the authentication cookie.
thread_local std::optional<SessionCandidate> preferred_session;

class Socket {
public:
	explicit Socket(int fd_ = -1): fd(fd_) {}
	~Socket() { if (fd >= 0) ::close(fd); }
	Socket(const Socket&) = delete;
	Socket& operator=(const Socket&) = delete;
	Socket(Socket&& other) noexcept: fd(other.fd) { other.fd = -1; }
	int get() const { return fd; }
	explicit operator bool() const { return fd >= 0; }
private:
	int fd;
};

uint16_t read_le16(const uint8_t* p) {
	return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t read_le32(const uint8_t* p) {
	return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
		(static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t read_be16(const uint8_t* p) {
	return (static_cast<uint16_t>(p[0]) << 8) | static_cast<uint16_t>(p[1]);
}

void append_le16(std::vector<uint8_t>& out, uint16_t value) {
	out.push_back(static_cast<uint8_t>(value));
	out.push_back(static_cast<uint8_t>(value >> 8));
}

void append_le32(std::vector<uint8_t>& out, uint32_t value) {
	out.push_back(static_cast<uint8_t>(value));
	out.push_back(static_cast<uint8_t>(value >> 8));
	out.push_back(static_cast<uint8_t>(value >> 16));
	out.push_back(static_cast<uint8_t>(value >> 24));
}

void append_pad4(std::vector<uint8_t>& out) {
	while (out.size() % 4) out.push_back(0);
}

bool send_all(int fd, const uint8_t* data, size_t size) {
	return desktop_io::send(fd, data, size, desktop_deadline);
}

bool recv_all(int fd, uint8_t* data, size_t size) {
	return desktop_io::receive(fd, data, size, desktop_deadline);
}

std::string read_binary_file(const std::string& path) {
	// Authority paths may come from another process: never block on a FIFO.
	const int fd = ::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) return {};
	Socket holder(fd);
	struct stat st{};
	if (::fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) return {};
	std::string result;
	char buffer[4096];
	while (result.size() <= 65536) {
		const auto n = ::read(fd, buffer, sizeof(buffer));
		if (n == 0) return result;
		if (n < 0) { if (errno == EINTR) continue; return {}; }
		result.append(buffer, static_cast<size_t>(n));
	}
	return {};
}

bool numeric_suffix(const char* text) {
	if (!text || !*text) return false;
	for (const char* p = text; *p; ++p) {
		if (!std::isdigit(static_cast<unsigned char>(*p))) return false;
	}
	return true;
}

bool parse_local_display(const std::string& display, std::string& number) {
	std::string value = display;
	if (value.compare(0, 5, "unix:") == 0) value.erase(0, 4);
	if (value.empty() || value.front() != ':') return false;
	size_t end = value.find('.', 1);
	if (end == std::string::npos) end = value.size();
	number = value.substr(1, end - 1);
	return numeric_suffix(number.c_str());
}

std::vector<std::string> display_numbers() {
	std::vector<std::string> result;
	if (const char* display = std::getenv("DISPLAY")) {
		std::string number;
		if (parse_local_display(display, number)) result.push_back(std::move(number));
	}
	DIR* dir = ::opendir("/tmp/.X11-unix");
	if (!dir) return result;
	while (dirent* entry = ::readdir(dir)) {
		if (entry->d_name[0] == 'X' && numeric_suffix(entry->d_name + 1)) result.emplace_back(entry->d_name + 1);
	}
	::closedir(dir);
	std::sort(result.begin(), result.end(), [](const std::string& a, const std::string& b) {
		if (a.size() != b.size()) return a.size() < b.size();
		return a < b;
	});
	result.erase(std::unique(result.begin(), result.end()), result.end());
	return result;
}

void add_auth_path(std::vector<std::string>& paths, std::set<std::string>& seen, const std::string& path) {
	if (!path.empty() && ::access(path.c_str(), R_OK) == 0 && seen.insert(path).second) paths.push_back(path);
}

std::vector<std::string> authority_paths() {
	std::vector<std::string> result;
	std::set<std::string> seen;
	if (const char* auth = std::getenv("XAUTHORITY")) add_auth_path(result, seen, auth);
	if (const char* home = std::getenv("HOME")) add_auth_path(result, seen, std::string(home) + "/.Xauthority");

	add_auth_path(result, seen, "/root/.Xauthority");

	for (const char* pattern: {
		"/home/*/.Xauthority",
		"/run/user/*/gdm/Xauthority",
		"/run/user/*/.Xauthority",
		"/run/user/*/.mutter-Xwaylandauth.*",
		"/run/lightdm/root/:*",
		"/var/run/lightdm/root/:*"
	}) {
		glob_t matches{};
		if (::glob(pattern, 0, nullptr, &matches) == 0) {
			for (size_t i = 0; i < matches.gl_pathc; ++i) add_auth_path(result, seen, matches.gl_pathv[i]);
		}
		::globfree(&matches);
	}
	return result;
}

void add_session(std::vector<SessionCandidate>& result, std::set<std::string>& seen,
	const std::string& display, const std::string& xauthority)
{
	std::string number;
	if (!parse_local_display(display, number)) return;
	const std::string key = number + "\n" + xauthority;
	if (seen.insert(key).second) result.push_back({std::move(number), xauthority});
}

void add_process_sessions(std::vector<SessionCandidate>& result, std::set<std::string>& seen) {
	DIR* proc = ::opendir("/proc");
	if (!proc) return;
	while (dirent* entry = ::readdir(proc)) {
		if (DesktopClock::now() >= desktop_deadline) break;
		if (!numeric_suffix(entry->d_name)) continue;
		const std::string env = read_binary_file(std::string("/proc/") + entry->d_name + "/environ");
		if (env.empty()) continue;
		std::string display, xauthority, home;
		for (size_t pos = 0; pos < env.size();) {
			size_t end = env.find('\0', pos);
			if (end == std::string::npos) end = env.size();
			const std::string item = env.substr(pos, end - pos);
			if (item.compare(0, 8, "DISPLAY=") == 0) display = item.substr(8);
			else if (item.compare(0, 11, "XAUTHORITY=") == 0) xauthority = item.substr(11);
			else if (item.compare(0, 5, "HOME=") == 0) home = item.substr(5);
			pos = end + 1;
		}
		if (display.empty()) continue;
		if (xauthority.empty() && !home.empty()) {
			const std::string fallback = home + "/.Xauthority";
			if (::access(fallback.c_str(), R_OK) == 0) xauthority = fallback;
		}
		add_session(result, seen, display, xauthority);
	}
	::closedir(proc);
}

std::vector<SessionCandidate> find_sessions() {
	std::vector<SessionCandidate> result;
	std::set<std::string> seen;
	add_process_sessions(result, seen);
	if (const char* display = std::getenv("DISPLAY")) {
		std::string auth;
		if (const char* value = std::getenv("XAUTHORITY")) auth = value;
		add_session(result, seen, display, auth);
	}
	const auto displays = display_numbers();
	const auto auths = authority_paths();
	for (const auto& display: displays) {
		for (const auto& auth: auths) {
			const std::string key = display + "\n" + auth;
			if (seen.insert(key).second) result.push_back({display, auth});
		}
		const std::string key = display + "\n";
		if (seen.insert(key).second) result.push_back({display, {}});
	}
	return result;
}

bool read_xauthority(const SessionCandidate& session, std::string& name, std::vector<uint8_t>& data) {
	if (session.xauthority.empty()) return true;
	const std::string bytes = read_binary_file(session.xauthority);
	if (bytes.empty()) return false;
	size_t pos = 0;

	auto read_field = [&](std::string& field) -> bool {
		if (pos + 2 > bytes.size()) return false;
		uint16_t size = read_be16(reinterpret_cast<const uint8_t*>(bytes.data() + pos));
		pos += 2;
		if (pos + size > bytes.size()) return false;
		field.assign(bytes.data() + pos, size);
		pos += size;
		return true;
	};

	while (pos + 2 <= bytes.size()) {
		pos += 2;
		std::string address, number, auth_name, auth_data;
		if (!read_field(address) || !read_field(number) || !read_field(auth_name) || !read_field(auth_data)) break;
		if (number == session.display_number && auth_name == "MIT-MAGIC-COOKIE-1") {
			name = std::move(auth_name);
			data.assign(auth_data.begin(), auth_data.end());
			return true;
		}
	}
	return false;
}

Socket make_x11_socket() {
	Socket socket(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
	if (!socket) return socket;
	timeval timeout{0, 250000};
	::setsockopt(socket.get(), SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
	::setsockopt(socket.get(), SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
	return socket;
}

Socket connect_x11(const std::string& number) {
	const std::string path = "/tmp/.X11-unix/X" + number;
	sockaddr_un addr{};
	addr.sun_family = AF_UNIX;
	if (path.size() >= sizeof(addr.sun_path)) return Socket();

	Socket pathname = make_x11_socket();
	if (pathname) {
		std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
		const socklen_t len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + path.size() + 1);
		if (::connect(pathname.get(), reinterpret_cast<sockaddr*>(&addr), len) == 0) return pathname;
	}

	Socket abstract = make_x11_socket();
	if (!abstract) return abstract;
	addr = {};
	addr.sun_family = AF_UNIX;
	addr.sun_path[0] = '\0';
	std::memcpy(addr.sun_path + 1, path.data(), path.size());
	const socklen_t len = static_cast<socklen_t>(offsetof(sockaddr_un, sun_path) + 1 + path.size());
	if (::connect(abstract.get(), reinterpret_cast<sockaddr*>(&addr), len) == 0) return abstract;
	return Socket();
}

bool x11_setup(int fd, const SessionCandidate& session, uint32_t& root) {
	std::string auth_name;
	std::vector<uint8_t> auth_data;
	if (!read_xauthority(session, auth_name, auth_data)) return false;
	std::vector<uint8_t> request;
	request.push_back('l');
	request.push_back(0);
	append_le16(request, 11);
	append_le16(request, 0);
	append_le16(request, static_cast<uint16_t>(auth_name.size()));
	append_le16(request, static_cast<uint16_t>(auth_data.size()));
	append_le16(request, 0);
	request.insert(request.end(), auth_name.begin(), auth_name.end());
	append_pad4(request);
	request.insert(request.end(), auth_data.begin(), auth_data.end());
	append_pad4(request);
	if (!send_all(fd, request.data(), request.size())) return false;

	uint8_t header[8]{};
	if (!recv_all(fd, header, sizeof(header))) return false;
	const uint16_t extra_units = read_le16(header + 6);
	std::vector<uint8_t> body(static_cast<size_t>(extra_units) * 4);
	if (!body.empty() && !recv_all(fd, body.data(), body.size())) return false;
	if (header[0] != 1 || body.size() < 32 || body[20] == 0) return false;
	const uint16_t vendor_len = read_le16(body.data() + 16);
	const uint8_t formats = body[21];
	const size_t vendor_padded = (static_cast<size_t>(vendor_len) + 3) & ~size_t(3);
	const size_t screen_offset = 32 + vendor_padded + static_cast<size_t>(formats) * 8;
	if (screen_offset + 4 > body.size()) return false;
	root = read_le32(body.data() + screen_offset);
	return root != 0;
}

bool recv_reply(int fd, uint8_t reply[32], std::vector<uint8_t>* extra = nullptr) {
	if (!recv_all(fd, reply, 32) || reply[0] != 1) return false;
	const uint32_t units = read_le32(reply + 4);
	if (units > 1024) return false; // Only tiny property replies are requested.
	if (extra) {
		extra->resize(static_cast<size_t>(units) * 4);
		return extra->empty() || recv_all(fd, extra->data(), extra->size());
	}
	if (units == 0) return true;
	std::vector<uint8_t> discard(static_cast<size_t>(units) * 4);
	return recv_all(fd, discard.data(), discard.size());
}

bool intern_atom(int fd, const std::string& name, uint32_t& atom) {
	std::vector<uint8_t> request;
	request.push_back(16);
	request.push_back(1);

	append_le16(request, static_cast<uint16_t>(2 + (name.size() + 3) / 4));
	append_le16(request, static_cast<uint16_t>(name.size()));
	append_le16(request, 0);
	request.insert(request.end(), name.begin(), name.end());
	append_pad4(request);
	if (!send_all(fd, request.data(), request.size())) return false;
	uint8_t reply[32]{};
	if (!recv_reply(fd, reply)) return false;
	atom = read_le32(reply + 8);
	return atom != 0;
}

bool active_window_id(int fd, uint32_t root, uint32_t property, uint32_t& window) {
	std::vector<uint8_t> request;
	request.push_back(20);
	request.push_back(0);
	append_le16(request, 6);
	append_le32(request, root);
	append_le32(request, property);
	append_le32(request, 0);
	append_le32(request, 0);
	append_le32(request, 1);
	if (!send_all(fd, request.data(), request.size())) return false;
	uint8_t reply[32]{};
	std::vector<uint8_t> extra;
	if (!recv_reply(fd, reply, &extra)) return false;
	if (reply[1] != 32 || read_le32(reply + 16) < 1 || extra.size() < 4) return false;
	window = read_le32(extra.data());
	return window != 0;
}

bool window_geometry(int fd, uint32_t window, uint32_t root, ActiveWindowGeometry& result) {

	std::vector<uint8_t> geometry;
	geometry.push_back(14);
	geometry.push_back(0);
	append_le16(geometry, 2);
	append_le32(geometry, window);
	if (!send_all(fd, geometry.data(), geometry.size())) return false;
	uint8_t geometry_reply[32]{};
	if (!recv_reply(fd, geometry_reply)) return false;

	std::vector<uint8_t> translate;
	translate.push_back(40);
	translate.push_back(0);
	append_le16(translate, 4);
	append_le32(translate, window);
	append_le32(translate, root);
	append_le16(translate, 0);
	append_le16(translate, 0);
	if (!send_all(fd, translate.data(), translate.size())) return false;
	uint8_t translate_reply[32]{};
	if (!recv_reply(fd, translate_reply)) return false;

	result.x = static_cast<int16_t>(read_le16(translate_reply + 12));
	result.y = static_cast<int16_t>(read_le16(translate_reply + 14));
	result.width = read_le16(geometry_reply + 16);
	result.height = read_le16(geometry_reply + 18);
	return true;
}

ActiveWindowGeometry query_session(const SessionCandidate& session) {
	ActiveWindowGeometry result;
	Socket socket = connect_x11(session.display_number);
	if (!socket) return result;

	uint32_t root = 0;
	if (!x11_setup(socket.get(), session, root)) return result;
	uint32_t property = 0;
	if (!intern_atom(socket.get(), "_NET_ACTIVE_WINDOW", property)) return result;
	uint32_t window = 0;
	if (!active_window_id(socket.get(), root, property, window)) return result;
	if (!window_geometry(socket.get(), window, root, result)) return ActiveWindowGeometry{};
	return result;
}

} // namespace

ActiveWindowGeometry get_active_window_geometry() {
	desktop_deadline = DesktopClock::now() + std::chrono::seconds(2);
	try {
		if (preferred_session) {
			auto geometry = query_session(*preferred_session);
			if (geometry.width || geometry.height) return geometry;
			preferred_session.reset();
		}
		for (const auto& session: find_sessions()) {
			if (DesktopClock::now() >= desktop_deadline) break;
			ActiveWindowGeometry geometry = query_session(session);
			if (geometry.width || geometry.height) {
				preferred_session = session;
				return geometry;
			}
		}
	} catch (...) {
	}
	return {};
}

bool get_pointer_position(int32_t& x, int32_t& y) {
	desktop_deadline = DesktopClock::now() + std::chrono::seconds(2);
	auto query = [&](const SessionCandidate& session) {
		Socket socket = connect_x11(session.display_number);
		uint32_t root = 0;
		if (!socket || !x11_setup(socket.get(), session, root)) return false;
		std::vector<uint8_t> request{38, 0}; // QueryPointer
		append_le16(request, 2);
		append_le32(request, root);
		uint8_t reply[32]{};
		if (!send_all(socket.get(), request.data(), request.size()) ||
			!recv_reply(socket.get(), reply) || !reply[1]) return false;
		x = static_cast<int16_t>(read_le16(reply + 16));
		y = static_cast<int16_t>(read_le16(reply + 18));
		return true;
	};
	if (preferred_session) {
		if (query(*preferred_session)) return true;
		preferred_session.reset();
	}
	for (const auto& session: find_sessions()) {
		if (DesktopClock::now() >= desktop_deadline) break;
		if (query(session)) { preferred_session = session; return true; }
	}
	return false;
}

#else

ActiveWindowGeometry get_active_window_geometry() {
	return {};
}

bool get_pointer_position(int32_t&, int32_t&) { return false; }

#endif
