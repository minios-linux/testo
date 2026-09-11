#include "Output.hpp"
#include <ghc/filesystem.hpp>
#include <cerrno>
#include <fcntl.h>
#include <iomanip>
#include <random>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <linux/fs.h>
#include <unistd.h>

namespace recorder {
namespace {
void fail(const char* message) { throw std::system_error(errno, std::generic_category(), message); }
bool leaf(const std::string& name) {
	return !name.empty() && name != "." && name != ".." && name.size() < 240 &&
		name.find('/') == std::string::npos && name.find('\0') == std::string::npos;
}
bool same_inode(int directory, const std::string& name, int descriptor) {
	struct stat a{}, b{};
	return !::fstatat(directory, name.c_str(), &a, AT_SYMLINK_NOFOLLOW) && !::fstat(descriptor, &b) &&
		a.st_dev == b.st_dev && a.st_ino == b.st_ino;
}
}
Output::Output(const std::string& scenario_path) {
	const auto path = ghc::filesystem::absolute(scenario_path);
	filename = path.filename().string();
	if (!leaf(filename) || path.extension() != ".testo") throw std::invalid_argument("Output must name a new .testo file");
	parent = ::open(path.parent_path().c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (parent < 0) fail("Open output directory");
	bool created = false;
	try {
		struct stat existing{};
		if (!::fstatat(parent, filename.c_str(), &existing, AT_SYMLINK_NOFOLLOW))
			throw std::runtime_error("Output already exists; refusing to overwrite it");
		if (errno != ENOENT) fail("Inspect output path");
		std::random_device random;
		for (int attempt = 0; attempt < 20; ++attempt) {
			std::ostringstream nonce; nonce << std::hex << random() << random() << random();
			asset_name = "recording-assets-" + nonce.str();
			temporary = "." + asset_name + ".tmp";
			if (::mkdirat(parent, temporary.c_str(), 0700) == 0) { created = true; break; }
			if (errno != EEXIST || attempt == 19) fail("Create private output staging");
		}
		stage = ::openat(parent, temporary.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
		if (stage < 0) fail("Open output staging");
	} catch (...) {
		if (created) ::unlinkat(parent, temporary.c_str(), AT_REMOVEDIR);
		::close(parent); parent = -1;
		throw;
	}
}
Output::~Output() {
	if (!published && stage >= 0) {
		for (const auto& name: files) ::unlinkat(stage, name.c_str(), 0);
		const auto& directory = renamed ? asset_name : temporary;
		if (same_inode(parent, directory, stage)) ::unlinkat(parent, directory.c_str(), AT_REMOVEDIR);
	}
	if (stage >= 0) ::close(stage);
	if (parent >= 0) ::close(parent);
}
void Output::write(const std::string& name, const uint8_t* data, size_t size) {
	if (!leaf(name) || published || renamed) throw std::invalid_argument("Invalid staged output name or state");
	if (size > 512u*1024u*1024u - bytes_written) throw std::runtime_error("Recording project exceeds 512 MiB");
	const size_t original_size = size;
	const int fd = ::openat(stage, name.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (fd < 0) fail("Create staged output");
	try {
		files.push_back(name);
		while (size) {
			const auto written = ::write(fd, data, size);
			if (written < 0 && errno == EINTR) continue;
			if (written <= 0) fail("Write output");
			data += written; size -= static_cast<size_t>(written);
		}
		if (::fsync(fd)) fail("Synchronize output");
		::close(fd);
		bytes_written += original_size;
	} catch (...) { ::close(fd); ::unlinkat(stage, name.c_str(), 0); throw; }
}
void Output::asset(const std::string& name, const std::vector<uint8_t>& data) {
	if (name == "scenario.testo" || data.empty() || data.size() > 64u*1024u*1024u || files.size() >= 10000)
		throw std::invalid_argument("Invalid recording asset");
	write(name, data.data(), data.size());
}
void Output::publish(const std::string& scenario) {
	if (published || scenario.size() > 32u*1024u*1024u) throw std::runtime_error("Invalid scenario publication");
	write("scenario.testo", reinterpret_cast<const uint8_t*>(scenario.data()), scenario.size());
	if (::fsync(stage)) fail("Synchronize staging directory");
	if (::syscall(SYS_renameat2, parent, temporary.c_str(), parent, asset_name.c_str(), RENAME_NOREPLACE))
		fail("Publish recording assets without replacement");
	renamed = true;
	if (!same_inode(parent, asset_name, stage)) throw std::runtime_error("Output assets changed before publication");
	// Hard-link creation is atomic and refuses an existing file, directory or symlink.
	if (::linkat(stage, "scenario.testo", parent, filename.c_str(), 0)) fail("Publish scenario without replacement");
	published = true;
	if (::fsync(parent)) fail("Scenario published, but directory durability could not be confirmed");
}
}
