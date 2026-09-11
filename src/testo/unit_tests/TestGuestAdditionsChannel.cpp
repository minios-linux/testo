#include <catch.hpp>

#include "../../testo_guest_additions/src/Channel.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

struct FragmentingChannel: Channel {
	std::vector<uint8_t> incoming;
	size_t offset = 0;
	std::vector<uint8_t> outgoing;

	size_t read(uint8_t* data, size_t size) override {
		if (offset >= incoming.size()) return 0;
		const size_t n = std::min<size_t>(1, size);
		std::memcpy(data, incoming.data() + offset, n);
		offset += n;
		return n;
	}

	size_t write(uint8_t* data, size_t size) override {
		outgoing.insert(outgoing.end(), data, data + size);
		return size;
	}
};

void queue_frame(FragmentingChannel& channel, const nlohmann::json& message) {
	const std::string text = message.dump();
	const uint32_t size = static_cast<uint32_t>(text.size());
	const auto* size_bytes = reinterpret_cast<const uint8_t*>(&size);
	channel.incoming.insert(channel.incoming.end(), size_bytes, size_bytes + sizeof(size));
	channel.incoming.insert(channel.incoming.end(), text.begin(), text.end());
}

} // namespace

TEST_CASE("guest additions channel accepts fragmented frame headers") {
	FragmentingChannel channel;
	queue_frame(channel, {
		{"method", "check_avaliable"},
		{"version", "9.9.9"},
	});

	const auto message = channel.receive();
	REQUIRE(message.at("method") == "check_avaliable");
	REQUIRE(message.at("version") == "9.9.9");
	REQUIRE(channel.offset == channel.incoming.size());
}


TEST_CASE("guest additions channel rejects zero and oversized frame lengths") {
	for (uint32_t size: {0u, 1u, 16u * 1024u * 1024u + 1u, 0xffffffffu}) {
		FragmentingChannel channel;
		const auto* bytes = reinterpret_cast<const uint8_t*>(&size);
		channel.incoming.insert(channel.incoming.end(), bytes, bytes + sizeof(size));
		REQUIRE_THROWS_WITH(channel.receive(), "Invalid guest channel frame length");
		REQUIRE(channel.offset == sizeof(size));
	}
}

TEST_CASE("guest additions channel rejects a truncated fragmented payload") {
	FragmentingChannel channel;
	const uint32_t size = 8;
	const auto* bytes = reinterpret_cast<const uint8_t*>(&size);
	channel.incoming.insert(channel.incoming.end(), bytes, bytes + sizeof(size));
	channel.incoming.insert(channel.incoming.end(), {'{', '"', 'x'});
	REQUIRE_THROWS_WITH(channel.receive(), "EOF while reading");
}


TEST_CASE("guest additions channel rejects a header shifted by stale bytes") {
	FragmentingChannel channel;
	const nlohmann::json message = {{"method", "check_avaliable"}, {"version", "3.6.8"}};
	const std::string text = message.dump();
	const uint32_t size = static_cast<uint32_t>(text.size());
	channel.incoming.push_back(0xff); // stale byte from a vanished connection
	const auto* bytes = reinterpret_cast<const uint8_t*>(&size);
	channel.incoming.insert(channel.incoming.end(), bytes, bytes + sizeof(size));
	channel.incoming.insert(channel.incoming.end(), text.begin(), text.end());
	REQUIRE_THROWS_WITH(channel.receive(), "Invalid guest channel frame prefix");
	REQUIRE(channel.offset == sizeof(size) + 1);
}
