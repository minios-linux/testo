#include <catch.hpp>
#include "../../testo_guest_additions_protocol/GuestAdditions.hpp"

#include <cstring>
#include <stdexcept>
#include <vector>

namespace {
struct FakeGuestAdditions: GuestAdditions {
	std::vector<uint8_t> sent;
	std::vector<uint8_t> incoming;
	size_t incoming_offset = 0;

	void queue_response(nlohmann::json response) {
		response["version"] = "9.9.9";
		auto text = response.dump();
		uint32_t size = static_cast<uint32_t>(text.size());
		auto* size_bytes = reinterpret_cast<uint8_t*>(&size);
		incoming.insert(incoming.end(), size_bytes, size_bytes + sizeof(size));
		incoming.insert(incoming.end(), text.begin(), text.end());
	}

	std::vector<nlohmann::json> sent_requests() const {
		std::vector<nlohmann::json> result;
		size_t offset = 0;
		while (offset < sent.size()) {
			if (sent.size() - offset < sizeof(uint32_t)) throw std::runtime_error("short header");
			uint32_t size = 0;
			std::memcpy(&size, sent.data() + offset, sizeof(size));
			offset += sizeof(size);
			if (size > sent.size() - offset) throw std::runtime_error("short payload");
			result.push_back(nlohmann::json::parse(sent.begin() + offset, sent.begin() + offset + size));
			offset += size;
		}
		return result;
	}

	nlohmann::json sent_request() const {
		if (sent.size() < sizeof(uint32_t)) throw std::runtime_error("missing request");
		uint32_t size = 0;
		std::memcpy(&size, sent.data(), sizeof(size));
		if (sent.size() != sizeof(size) + size) throw std::runtime_error("invalid request size");
		return nlohmann::json::parse(sent.begin() + sizeof(size), sent.end());
	}

protected:
	void send_raw(const uint8_t* data, size_t size) override {
		sent.insert(sent.end(), data, data + size);
	}

	void recv_raw(uint8_t* data, size_t size) override {
		if (incoming_offset + size > incoming.size()) {
			throw std::runtime_error("not enough queued response data");
		}
		std::memcpy(data, incoming.data() + incoming_offset, size);
		incoming_offset += size;
	}
};

}

TEST_CASE("current GA get_file_info request shape") {
	FakeGuestAdditions ga;
	ga.queue_response({
		{"success", true},
		{"result", {{"size", 123}}}
	});

	auto info = ga.get_file_info("/tmp/payload.bin");
	REQUIRE(info.at("size").get<uint64_t>() == 123);

	auto request = ga.sent_request();
	REQUIRE(request.at("method") == "get_file_info");
	REQUIRE(request.at("args").is_object());
	REQUIRE(request.at("args").at("path") == "/tmp/payload.bin");
	REQUIRE(request.at("version").is_string());
}

TEST_CASE("current GA active_window request and response shape") {
	FakeGuestAdditions ga;
	ga.queue_response({
		{"success", true},
		{"x", 10}, {"y", 20}, {"width", 640}, {"height", 480}
	});

	auto geometry = ga.active_window();
	REQUIRE(geometry.at("x") == 10);
	REQUIRE(geometry.at("y") == 20);
	REQUIRE(geometry.at("width") == 640);
	REQUIRE(geometry.at("height") == 480);

	auto request = ga.sent_request();
	REQUIRE(request.at("method") == "active_window");
	REQUIRE(request.count("args") == 0);
	REQUIRE(request.at("version").is_string());
}


TEST_CASE("generated exec scripts remain in the guest") {
	FakeGuestAdditions ga;

	ga.remove_from_guest("/tmp/cleanup.sh");
	REQUIRE(ga.sent.empty());
}

TEST_CASE("malformed GA output strings are rejected") {
	for (const auto& encoded: {"", "Zm9v"}) {
		FakeGuestAdditions ga;
		ga.queue_response({{"success", true}, {"result", {
			{"status", "pending"}, {"stdout", encoded}
		}}});
		bool called = false;
		REQUIRE_THROWS_WITH(ga.execute("true", {}, [&](const std::string&) {
			called = true;
		}), "Expect null-terminated string");
		REQUIRE_FALSE(called);
	}
}

TEST_CASE("malformed GA error strings are rejected") {
	for (const auto& encoded: {"", "Zm9v"}) {
		FakeGuestAdditions ga;
		ga.queue_response({{"success", false}, {"error", encoded}});
		REQUIRE_THROWS_WITH(ga.get_file_info("/tmp/missing"),
			"Expect null-terminated string");
	}
}

TEST_CASE("GA accepts a properly terminated empty output") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", true}, {"result", {
		{"status", "pending"}, {"stdout", "AA=="}
	}}});
	ga.queue_response({{"success", true}, {"result", {
		{"status", "finished"}, {"exit_code", 0},
		{"vars", nlohmann::json::array()}
	}}});
	std::vector<std::string> output;
	auto result = ga.execute("true", {}, [&](const std::string& chunk) {
		output.push_back(chunk);
	});
	REQUIRE(output.size() == 1);
	REQUIRE(output.front().empty());
	REQUIRE(result.at("exit_code") == 0);
	REQUIRE(result.at("status") == "finished");
}

TEST_CASE("GA accepts a properly terminated empty error") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", false}, {"error", "AA=="}});
	REQUIRE_THROWS_WITH(ga.get_file_info("/tmp/missing"), "");
}

TEST_CASE("GA recording forwards events without execute envelopes") {
	FakeGuestAdditions ga;
	std::vector<nlohmann::json> events;
	for (int value: {1, 2, 0}) {
		ga.queue_response({{"success", true}, {"status", "pending"},
			{"type", 0}, {"code", 30}, {"value", value}});
	}
	ga.queue_response({{"success", true}, {"status", "finished"}});
	ga.record([&](const nlohmann::json& event) { events.push_back(event); });
	REQUIRE(events.size() == 3);
	REQUIRE(events[0].at("value") == 1);
	REQUIRE(events[1].at("value") == 2);
	REQUIRE(events[2].at("value") == 0);
	REQUIRE(events[0].at("type") == 0);
	REQUIRE(events[0].at("code") == 30);
	const auto request = ga.sent_request();
	REQUIRE(request.at("method") == "record");
	REQUIRE(request.count("args") == 0);
	REQUIRE(request.at("version").is_string());
	REQUIRE(ga.incoming_offset == ga.incoming.size());
}

TEST_CASE("GA recording acknowledges matches after the callback") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", true}, {"status", "match"}, {"x", -7}, {"y", 20}});
	ga.queue_response({{"success", true}, {"status", "pending"},
		{"type", 1}, {"code", 272}, {"value", 1}});
	ga.queue_response({{"success", true}, {"status", "finished"}});
	size_t calls = 0;
	ga.record([&](const nlohmann::json& event) {
		++calls;
		const auto requests = ga.sent_requests();
		if (event.at("status") == "match") {
			REQUIRE(requests.size() == 1);
			REQUIRE(event.at("x") == -7);
			REQUIRE(event.at("y") == 20);
		} else {
			REQUIRE(requests.size() == 2);
			REQUIRE(event.at("type") == 1);
		}
	});
	REQUIRE(calls == 2);
	const auto requests = ga.sent_requests();
	REQUIRE(requests.size() == 2);
	REQUIRE(requests[1].at("status") == "ready");
	REQUIRE(requests[1].at("version").is_string());
	REQUIRE(requests[1].size() == 2);
}

TEST_CASE("GA recording stops at finished and permits another request") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", true}, {"status", "finished"}});
	ga.queue_response({{"success", true}, {"result", {{"size", 456}}}});
	size_t calls = 0;
	ga.record([&](const nlohmann::json&) { ++calls; });
	REQUIRE(calls == 0);
	REQUIRE(ga.get_file_info("/tmp/after-record").at("size") == 456);
	const auto requests = ga.sent_requests();
	REQUIRE(requests.size() == 2);
	REQUIRE(requests[1].at("method") == "get_file_info");
	REQUIRE(ga.incoming_offset == ga.incoming.size());
}

TEST_CASE("GA recording sessions can repeat on the same channel") {
	FakeGuestAdditions ga;
	for (int i = 0; i < 2; ++i) {
		ga.queue_response({{"success", true}, {"status", "finished"}});
		ga.record([](const nlohmann::json&) {});
	}
	const auto requests = ga.sent_requests();
	REQUIRE(requests.size() == 2);
	REQUIRE(requests[0].at("method") == "record");
	REQUIRE(requests[1].at("method") == "record");
}

TEST_CASE("GA recording rejects invalid stream statuses") {
	for (const nlohmann::json& status: {nlohmann::json("unknown"), nlohmann::json(1)}) {
		FakeGuestAdditions ga;
		ga.queue_response({{"success", true}, {"status", status}});
		bool called = false;
		REQUIRE_THROWS(ga.record([&](const nlohmann::json&) { called = true; }));
		REQUIRE_FALSE(called);
		REQUIRE(ga.sent_requests().size() == 1);
	}
	FakeGuestAdditions ga;
	ga.queue_response({{"success", true}});
	REQUIRE_THROWS(ga.record([](const nlohmann::json&) {}));
}

TEST_CASE("GA recording propagates guest errors") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", false}, {"error", "ZGVuaWVkAA=="}});
	REQUIRE_THROWS_WITH(ga.record([](const nlohmann::json&) {}), "denied");
	REQUIRE(ga.sent_requests().size() == 1);
}

TEST_CASE("GA recording does not acknowledge a failed callback") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", true}, {"status", "match"}, {"x", 1}, {"y", 2}});
	REQUIRE_THROWS_WITH(ga.record([](const nlohmann::json&) {
		throw std::runtime_error("consumer failed");
	}), "consumer failed");
	REQUIRE(ga.sent_requests().size() == 1);
}

TEST_CASE("GA recording requires a callback before starting") {
	FakeGuestAdditions ga;
	REQUIRE_THROWS_WITH(ga.record({}), "Recording requires an event callback");
	REQUIRE(ga.sent.empty());
}

TEST_CASE("GA recording propagates truncated transport data") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", true}, {"status", "finished"}});
	ga.incoming.pop_back();
	REQUIRE_THROWS_WITH(ga.record([](const nlohmann::json&) {}),
		"not enough queued response data");
}

TEST_CASE("GA recording forwards pointer moves without acknowledging them") {
	FakeGuestAdditions ga;
	ga.queue_response({{"success", true}, {"status", "move"}, {"x", 10}, {"y", 20}});
	ga.queue_response({{"success", true}, {"status", "finished"}});
	int count = 0;
	ga.record([&](const nlohmann::json& event) {
		REQUIRE(event.at("status") == "move");
		REQUIRE(event.at("x") == 10);
		++count;
	});
	REQUIRE(count == 1);
	REQUIRE(ga.sent_request().at("method") == "record");
}

TEST_CASE("recording response length is bounded before body allocation") {
	for (uint32_t size: {0u,65537u,0xffffffffu}) {
		FakeGuestAdditions ga;
		const auto* bytes=reinterpret_cast<const uint8_t*>(&size);
		ga.incoming.insert(ga.incoming.end(),bytes,bytes+sizeof(size));
		bool called=false;
		REQUIRE_THROWS_WITH(ga.record([&](const nlohmann::json&) { called=true; }),
			"Invalid guest response length");
		REQUIRE_FALSE(called);
		REQUIRE(ga.incoming_offset==4);
	}
}
