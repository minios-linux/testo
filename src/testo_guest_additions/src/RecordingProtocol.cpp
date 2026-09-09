#include "RecordingProtocol.hpp"
#include <stdexcept>

RecordingProtocol::RecordingProtocol(Send sender, Position locator, std::function<void()> acknowledge):
	send(std::move(sender)), position(std::move(locator)), ready(std::move(acknowledge)) {
	if (!send || !position || !ready) throw std::invalid_argument("Recording callbacks are required");
}

void RecordingProtocol::pending(int type, uint16_t code, int32_t value) {
	send({{"success", true}, {"status", "pending"}, {"type", type}, {"code", code}, {"value", value}});
}

void RecordingProtocol::keyboard(uint16_t code, int32_t value) {
	if (value == 1) pressed.insert(code);
	else if (value == 0) pressed.erase(code);
	pending(0, code, value);
}

void RecordingProtocol::button(uint16_t code, int32_t value) {
	const auto point = position();
	// Left clicks need a screenshot before delivery; other buttons only move.
	const bool match = code == 272;
	send({{"success", true}, {"status", match ? "match" : "move"},
		{"x", point.first}, {"y", point.second}});
	if (match) ready();
	pending(1, code, value);
}

void RecordingProtocol::wheel(uint16_t code, int32_t value) {
	pending(1, code, value);
}

bool RecordingProtocol::stopped() const {
	return (pressed.count(29) || pressed.count(97)) &&
		(pressed.count(125) || pressed.count(126)) && pressed.count(25);
}

void RecordingProtocol::finish() {
	send({{"success", true}, {"status", "finished"}});
}
