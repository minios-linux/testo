#pragma once
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>
#include <vector>

namespace recorder {
struct Event {
	int64_t milliseconds = 0;
	nlohmann::json frame;
	std::string target;
};
struct ScenarioOptions {
	std::string macro = "recording";
	bool preserve_timing = true;
	bool physical_key_holds = false;
	int64_t minimum_delay_ms = 20;
};
bool valid_identifier(const std::string& text);
std::string quote(const std::string& text);
// Converts supplied test events to text; has no VM or device access.
std::string scenario(const std::vector<Event>& events, const ScenarioOptions& options = {});
std::string key_name(uint16_t linux_code);
}
