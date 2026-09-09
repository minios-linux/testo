#include "ExecuteContext.hpp"
#include <stdexcept>

void ExecuteContext::set_var(const std::string& name, const std::string& value, bool global) {
	std::lock_guard<std::mutex> guard(mutex);
	if (!executing) {
		throw std::runtime_error("Variables can be set only during 'exec' action");
	}
	vars[name] = value;
	if (global) global_vars.insert(name);
}

std::string ExecuteContext::get_var(const std::string& name) {
	std::lock_guard<std::mutex> guard(mutex);
	if (!executing) {
		throw std::runtime_error("Variables can be get only during 'exec' action");
	}
	const auto found = vars.find(name);
	if (found == vars.end()) {
		throw std::runtime_error("Can't find a variable with a name " + name);
	}
	return found->second;
}

void ExecuteContext::begin(const nlohmann::json& initial) {
	std::lock_guard<std::mutex> guard(mutex);
	if (executing) throw std::logic_error("An exec action is already active");
	// Validate before publishing, so a bad request cannot leave half a context.
	std::map<std::string, std::string> next;
	for (const auto& item: initial.items()) next.emplace(item.key(), item.value().get<std::string>());
	vars.swap(next);
	global_vars.clear();
	executing = true;
}

nlohmann::json ExecuteContext::finish() {
	std::lock_guard<std::mutex> guard(mutex);
	if (!executing) throw std::logic_error("No exec action is active");
	executing = false;
	nlohmann::json result = nlohmann::json::array();
	for (const auto& item: vars) {
		result.push_back({{"name", item.first}, {"value", item.second},
			{"global", global_vars.count(item.first) != 0}});
	}
	return result;
}

void ExecuteContext::cancel() {
	std::lock_guard<std::mutex> guard(mutex);
	executing = false;
	vars.clear();
	global_vars.clear();
}
