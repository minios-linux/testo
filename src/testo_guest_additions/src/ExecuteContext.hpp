#pragma once

#include <map>
#include <mutex>
#include <set>
#include <string>
#include <nlohmann/json.hpp>

// Shared by the host worker and the local CLI worker. No lock is held
// across a command execution or transferred between those threads.
struct ExecuteContext {
	void set_var(const std::string& name, const std::string& value, bool global);
	std::string get_var(const std::string& name);
	void begin(const nlohmann::json& initial);
	nlohmann::json finish();
	void cancel();

private:
	std::mutex mutex;
	bool executing = false;
	std::map<std::string, std::string> vars;
	std::set<std::string> global_vars;
};
