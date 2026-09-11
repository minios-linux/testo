#include "Scenario.hpp"
#include <testo/KeyboardScancodes.hpp>
#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace recorder {
namespace {
bool modifier(int code) {
	return code == 29 || code == 97 || code == 42 || code == 54 ||
		code == 56 || code == 100 || code == 125 || code == 126;
}
bool stop_key(int code) { return code == 29 || code == 97 || code == 125 || code == 126 || code == 25; }
int64_t integer(const nlohmann::json& frame, const char* name, int64_t low, int64_t high) {
	const auto& value = frame.at(name);
	if (!value.is_number_integer() || (value.is_number_unsigned() && value.get<uint64_t>() > uint64_t(INT64_MAX)))
		throw std::runtime_error(std::string("Invalid event field: ") + name);
	const auto n = value.get<int64_t>();
	if (n < low || n > high) throw std::runtime_error(std::string("Event field outside supported range: ") + name);
	return n;
}
std::string mouse_name(int code) {
	switch (code) {
	case 272: return "lbtn";
	case 273: return "rbtn";
	case 274: return "mbtn";
	default: throw std::runtime_error("Unsupported mouse button: " + std::to_string(code));
	}
}
}

bool valid_identifier(const std::string& text) {
	if (text.empty() || text.size() > 64) return false;
	auto alpha = [](unsigned char c) { return c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
	if (!alpha(text.front())) return false;
	return std::all_of(text.begin(), text.end(), [&](unsigned char c) { return alpha(c) || (c >= '0' && c <= '9'); });
}

std::string quote(const std::string& text) {
	std::string result = "\"";
	for (unsigned char ch: text) {
		if (ch < 32 || ch == 127 || ch == '$') throw std::runtime_error("Unsafe character in generated asset path");
		if (ch == '\\' || ch == '"') result += '\\';
		result += char(ch);
	}
	return result + '"';
}

std::string key_name(uint16_t code) {
	for (const auto& entry: linux_keyboard_scancodes)
		if (entry.second == code) return ToString(entry.first);
	throw std::runtime_error("Unsupported Linux key code: " + std::to_string(code));
}

std::string scenario(const std::vector<Event>& events, const ScenarioOptions& options) {
	if (!valid_identifier(options.macro)) throw std::invalid_argument("Invalid recording macro name");
	if (options.minimum_delay_ms < 0) throw std::invalid_argument("Invalid minimum delay");
	if (events.size() > 100000) throw std::runtime_error("Recording event limit exceeded");
	int64_t previous = 0;
	std::set<int> end_keys;
	for (const auto& event: events) {
		if (event.milliseconds < previous || event.milliseconds > 86400000)
			throw std::runtime_error("Recording timestamps are not monotonic or exceed one day");
		previous = event.milliseconds;
		const auto& f = event.frame;
		if (!f.is_object() || !f.at("success").is_boolean() || !f.at("success").get<bool>())
			throw std::runtime_error("Invalid recording event envelope");
		const auto status = f.at("status").get<std::string>();
		if (status == "move" || status == "match") {
			integer(f, "x", 0, 32767); integer(f, "y", 0, 32767);
		} else if (status == "pending") {
			const auto type = integer(f, "type", 0, 1);
			const auto code = integer(f, "code", 0, 65535);
			const auto value = integer(f, "value", -120, 120);
			if (!type) {
				if (value < 0 || value > 2) throw std::runtime_error("Invalid keyboard transition");
				key_name(static_cast<uint16_t>(code));
				if (value == 1) end_keys.insert(code);
				if (value == 0) end_keys.erase(code);
			}
		} else throw std::runtime_error("Unexpected recording event: " + status);
	}
	size_t end = events.size();
	// Strip only the terminal stop chord, not earlier modifier use.
	if (end_keys.count(25) && (end_keys.count(29) || end_keys.count(97)) &&
		(end_keys.count(125) || end_keys.count(126))) {
		while (end) {
			const auto& f = events[end-1].frame;
			if (f.at("status") != "pending" || f.at("type") != 0 ||
				!stop_key(f.at("code").get<int>()) || f.at("value") == 0) break;
			--end;
		}
	}
	std::ostringstream output;
	output << "# Generated from an explicit guest recording session.\n";
	output << "macro " << options.macro << "() {\n";
	int64_t last_action = 0;
	auto emit = [&](const std::string& action, int64_t timestamp) {
		const auto delay = timestamp - last_action;
		if (options.preserve_timing && delay >= options.minimum_delay_ms && delay > 0)
			output << "\tsleep " << delay << "ms\n";
		output << '\t' << action << '\n';
		last_action = timestamp;
	};
	std::set<int> pressed, held;
	int mouse = 0;
	bool position_known = false;
	int x = 0, y = 0;
	for (size_t i = 0; i < end; ++i) {
		const auto& event = events[i]; const auto& f = event.frame;
		const auto status = f.at("status").get<std::string>();
		if (status == "match" || status == "move") {
			const int nx = f.at("x").get<int>(), ny = f.at("y").get<int>();
			// A held button records a drag endpoint, not a new visual target.
			const bool visual = !mouse && !event.target.empty();
			if (visual || !position_known || x != nx || y != ny)
				emit("mouse move " + (visual ? event.target : std::to_string(nx) + " " + std::to_string(ny)), event.milliseconds);
			x = nx; y = ny; position_known = true;
			continue;
		}
		const int type = f.at("type").get<int>(), code = f.at("code").get<int>(), value = f.at("value").get<int>();
		if (!type) {
			const auto name = key_name(code);
			const bool hold = options.physical_key_holds || modifier(code);
			if (value == 1) {
				if (!pressed.insert(code).second) throw std::runtime_error("Duplicate key press: " + name);
				if (hold) { held.insert(code); emit("hold " + name, event.milliseconds); }
				else emit("press " + name, event.milliseconds);
			} else if (value == 2) {
				if (!pressed.count(code)) throw std::runtime_error("Repeat without press: " + name);
				if (!hold) emit("press " + name, event.milliseconds);
			} else {
				if (!pressed.erase(code)) throw std::runtime_error("Release without recorded press: " + name);
				if (held.erase(code)) emit("release " + name, event.milliseconds);
			}
		} else if (code == 8) {
			if (!value) throw std::runtime_error("Zero wheel delta");
			if (f.count("x") || f.count("y")) {
				const int nx = integer(f, "x", 0, 32767), ny = integer(f, "y", 0, 32767);
				if (!position_known || nx != x || ny != y)
					emit("mouse move " + std::to_string(nx) + " " + std::to_string(ny), event.milliseconds);
				x = nx; y = ny; position_known = true;
			}
			for (int tick = 0; tick < std::abs(value); ++tick)
				emit(value > 0 ? "mouse wheel-up scroll 1" : "mouse wheel-down scroll 1", event.milliseconds);
		} else {
			const auto name = mouse_name(code);
			if (value == 1) {
				if (mouse) throw std::runtime_error("Overlapping mouse buttons cannot be represented by the test language");
				if (!position_known) throw std::runtime_error("Mouse button has no recorded position");
				mouse = code; emit("mouse hold " + name, event.milliseconds);
			} else if (!value) {
				if (mouse != code) throw std::runtime_error("Mouse release does not match held button");
				mouse = 0; emit("mouse release", event.milliseconds);
			} else throw std::runtime_error("Invalid mouse transition");
		}
	}
	// Even a normal stop while holding a modifier/button must produce a balanced macro.
	if (mouse) emit("mouse release", last_action);
	for (int code: held) emit("release " + key_name(code), last_action);
	output << "}\n";
	return output.str();
}
}
