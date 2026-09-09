#pragma once
#include <cstdint>
#include <functional>
#include <set>
#include <utility>
#include <nlohmann/json.hpp>

// Wire events are independent of evdev device enumeration and transport.
class RecordingProtocol {
public:
	using Send = std::function<void(nlohmann::json)>;
	using Position = std::function<std::pair<int32_t, int32_t>()>;
	RecordingProtocol(Send send, Position position, std::function<void()> ready);
	void keyboard(uint16_t code, int32_t value);
	void button(uint16_t code, int32_t value);
	void wheel(uint16_t code, int32_t value);
	bool stopped() const;
	void finish();
private:
	void pending(int type, uint16_t code, int32_t value);
	Send send;
	Position position;
	std::function<void()> ready;
	std::set<uint16_t> pressed;
};
