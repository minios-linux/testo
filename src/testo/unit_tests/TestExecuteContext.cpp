#include <catch.hpp>
#include "../../testo_guest_additions/src/ExecuteContext.hpp"
#include <future>
#include <thread>
#include <vector>

TEST_CASE("execution variables are unavailable outside an action") {
	ExecuteContext context;
	REQUIRE_THROWS_WITH(context.get_var("a"), "Variables can be get only during 'exec' action");
	REQUIRE_THROWS_WITH(context.set_var("a", "b", false), "Variables can be set only during 'exec' action");
	REQUIRE_THROWS(context.finish());
	context.cancel();
	context.cancel();
}

TEST_CASE("execution context preserves values and sticky global markers") {
	ExecuteContext context;
	context.begin({{"initial", "value"}});
	context.set_var("a", "first", true);
	context.set_var("a", "second", false);
	REQUIRE(context.get_var("initial") == "value");
	REQUIRE(context.finish() == nlohmann::json::array({
		{{"name", "a"}, {"value", "second"}, {"global", true}},
		{{"name", "initial"}, {"value", "value"}, {"global", false}}
	}));
	REQUIRE_THROWS(context.get_var("a"));
	context.begin(nlohmann::json::object());
	REQUIRE(context.finish().empty());
}

TEST_CASE("failed initialization and cancellation leave a reusable context") {
	ExecuteContext context;
	REQUIRE_THROWS(context.begin({{"a", "valid"}, {"z", 123}}));
	REQUIRE_THROWS(context.get_var("a"));
	context.begin({{"a", "kept"}});
	REQUIRE_THROWS(context.begin({{"a", "replacement"}}));
	REQUIRE(context.get_var("a") == "kept");
	context.cancel();
	REQUIRE_THROWS(context.get_var("a"));
	context.begin({{"new", "value"}});
	REQUIRE(context.finish().size() == 1);
}

TEST_CASE("execution context can be constructed and used by different workers") {
	ExecuteContext context;
	auto host = std::async(std::launch::async, [&] {
		context.begin({{"seed", "value"}});
	});
	host.get();
	auto cli = std::async(std::launch::async, [&] {
		context.set_var("answer", context.get_var("seed"), true);
	});
	cli.get();
	auto completion = std::async(std::launch::async, [&] { return context.finish(); });
	auto result = completion.get();
	REQUIRE(result.at(0).at("name") == "answer");
	REQUIRE(result.at(0).at("value") == "value");
	REQUIRE(result.at(0).at("global") == true);
}

TEST_CASE("concurrent CLI writers do not lose execution variables") {
	ExecuteContext context;
	context.begin(nlohmann::json::object());
	std::vector<std::future<void>> writers;
	for (int worker = 0; worker < 8; ++worker) {
		writers.push_back(std::async(std::launch::async, [&, worker] {
			for (int i = 0; i < 100; ++i) {
				auto name = std::to_string(worker) + ":" + std::to_string(i);
				context.set_var(name, name, worker % 2 == 0);
				if (context.get_var(name) != name) throw std::runtime_error("lost value");
			}
		}));
	}
	for (auto& writer: writers) writer.get();
	REQUIRE(context.finish().size() == 800);
	REQUIRE_THROWS(context.set_var("late", "value", false));
}
