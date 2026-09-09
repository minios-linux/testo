#pragma once

#include <cerrno>
#include <fcntl.h>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>

// Keep a separate, stable lock inode: removing a PID file must not let a
// second service instance acquire another lock while the first is alive.
class ServiceLock {
public:
	explicit ServiceLock(const char* path) {
		fd = ::open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
		if (fd < 0) throw std::system_error(errno, std::generic_category(), "Opening service lock");
		struct stat st{};
		if (::fstat(fd, &st) < 0 || !S_ISREG(st.st_mode)) {
			::close(fd); fd = -1;
			throw std::runtime_error("Service lock must be a regular file");
		}
		if (::flock(fd, LOCK_EX | LOCK_NB) < 0) {
			const int error = errno;
			::close(fd); fd = -1;
			if (error == EWOULDBLOCK || error == EAGAIN) return;
			throw std::system_error(error, std::generic_category(), "Locking service instance");
		}
	}
	~ServiceLock() { if (fd >= 0) ::close(fd); }
	ServiceLock(const ServiceLock&) = delete;
	ServiceLock& operator=(const ServiceLock&) = delete;
	explicit operator bool() const { return fd >= 0; }
private:
	int fd = -1;
};
