#ifdef __linux__
#include <catch.hpp>
#include "../../testo_guest_additions/src/ServiceLock.hpp"
#include <cstdlib>
#include <string>
#include <sys/wait.h>

namespace {
struct LockFixture {
	std::string dir, path;
	LockFixture() {
		char name[] = "/tmp/ga-lock-test.XXXXXX";
		if (!::mkdtemp(name)) throw std::runtime_error("mkdtemp");
		dir = name; path = dir + "/service.lock";
	}
	~LockFixture() {
		::unlink((dir + "/link").c_str());
		::unlink(path.c_str()); ::rmdir(dir.c_str());
	}
};
}

TEST_CASE("service lock excludes duplicate starts and is reusable after exit") {
	LockFixture f;
	{ ServiceLock owner(f.path.c_str());
	  REQUIRE(static_cast<bool>(owner));
	  ServiceLock duplicate(f.path.c_str()); REQUIRE_FALSE(static_cast<bool>(duplicate)); }
	ServiceLock next(f.path.c_str()); REQUIRE(static_cast<bool>(next));
}

TEST_CASE("service lock is held across the daemon fork") {
	LockFixture f;
	ServiceLock owner(f.path.c_str());
	REQUIRE(static_cast<bool>(owner));
	const pid_t child = ::fork();
	REQUIRE(child >= 0);
	if (!child) {
		try { ServiceLock duplicate(f.path.c_str()); ::_exit(duplicate ? 1 : 0); }
		catch (...) { ::_exit(2); }
	}
	int status = 0;
	REQUIRE(::waitpid(child, &status, 0) == child);
	REQUIRE(WIFEXITED(status));
	REQUIRE(WEXITSTATUS(status) == 0);
}

TEST_CASE("service lock refuses symlinks instead of locking another file") {
	LockFixture f;
	ServiceLock owner(f.path.c_str());
	const auto link = f.dir + "/link";
	REQUIRE(::symlink(f.path.c_str(), link.c_str()) == 0);
	REQUIRE_THROWS(ServiceLock(link.c_str()));
}
#endif
