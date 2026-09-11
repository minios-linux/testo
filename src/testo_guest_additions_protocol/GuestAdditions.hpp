
#pragma once

#include <functional>
#include <nlohmann/json.hpp>

#include <ghc/filesystem.hpp>
namespace fs = ghc::filesystem;

#include <version_number/VersionNumber.hpp>

struct GuestAdditions {
	virtual ~GuestAdditions() = default;

	bool is_avaliable(std::chrono::milliseconds timeout = std::chrono::seconds(3));
	void copy_to_guest(const fs::path& src, const fs::path& dst);
	nlohmann::json get_file_info(const fs::path& path);
	nlohmann::json active_window();
	void copy_from_guest(const fs::path& src, const fs::path& dst);
	void remove_from_guest(const fs::path& path);
	nlohmann::json execute(const std::string& command, const std::map<std::string, std::string>& vars,
		const std::function<void(const std::string&)>& callback);
	// The callback handles each event before a match is acknowledged.
	// On any exception, discard the connection; the stream may be unfinished.
	void record(const std::function<void(const nlohmann::json&)>& callback);
	std::string get_tmp_dir();
	bool mount(const std::string& folder_name, const fs::path& guest_path, bool permanent);
	nlohmann::json get_shared_folder_status(const std::string& folder_name);
	bool umount(const std::string& folder_name, bool permanent);

protected:
	void copy_file_to_guest(const fs::path& src, const fs::path& dst);
	void copy_dir_to_guest(const fs::path& src, const fs::path& dst);

	void send(nlohmann::json command);
	nlohmann::json recv(uint32_t max_bytes = UINT32_MAX);

	VersionNumber ver;

	virtual void send_raw(const uint8_t* data, size_t size) = 0;
	virtual void recv_raw(uint8_t* data, size_t size) = 0;
};

struct CLIGuestAdditions: GuestAdditions
{
	void set_var(const std::string& var_name, const std::string& var_value, bool global);
	std::string get_var(const std::string& var_name);
};
