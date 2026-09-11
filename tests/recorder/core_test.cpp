#define CATCH_CONFIG_MAIN
#include <catch.hpp>
#include <testo_recorder/Scenario.hpp>
#include <testo_recorder/Output.hpp>
#include <ghc/filesystem.hpp>
#include <fstream>
#include <unistd.h>
#include <sys/stat.h>

using namespace recorder;
namespace fs = ghc::filesystem;
namespace {
Event key(int code, int value, int64_t time = 0) {
	return {time, {{"success", true}, {"status", "pending"}, {"type", 0}, {"code", code}, {"value", value}}, {}};
}
Event button(int code, int value, int64_t time = 0) {
	return {time, {{"success", true}, {"status", "pending"}, {"type", 1}, {"code", code}, {"value", value}}, {}};
}
Event point(int x, int y, std::string target = {}, int64_t time = 0) {
	return {time, {{"success", true}, {"status", "match"}, {"x", x}, {"y", y}}, std::move(target)};
}
struct Directory {
	fs::path path;
	Directory() {
		char name[] = "/tmp/recorder-unit.XXXXXX";
		if (!::mkdtemp(name)) throw std::runtime_error("mkdtemp");
		path = name;
	}
	~Directory() { std::error_code ec; fs::remove_all(path, ec); }
};
std::string read(const fs::path& path) {
	std::ifstream file(path); return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}
size_t entries(const fs::path& dir) { return std::distance(fs::directory_iterator(dir), fs::directory_iterator()); }
}

TEST_CASE("simple keys and repeats generate deterministic press actions") {
	const auto text = scenario({key(30,1),key(30,2),key(30,0)});
	REQUIRE(text.find("\tpress A\n\tpress A\n") != std::string::npos);
	REQUIRE(text.find("hold") == std::string::npos);
}
TEST_CASE("modifiers remain held across ordinary keys") {
	const auto text = scenario({key(29,1),key(30,1),key(30,0),key(29,0)});
	REQUIRE(text.find("hold LEFTCTRL\n\tpress A\n\trelease LEFTCTRL") != std::string::npos);
}
TEST_CASE("physical mode preserves key holding and delegates autorepeat to guest") {
	ScenarioOptions o; o.physical_key_holds = true;
	const auto text = scenario({key(30,1),key(30,2,400),key(30,0,600)},o);
	REQUIRE(text.find("hold A\n\tsleep 600ms\n\trelease A") != std::string::npos);
	REQUIRE(text.find("press A") == std::string::npos);
}
TEST_CASE("stop chord is excluded on either modifier side") {
	for (int ctrl: {29,97}) for (int meta: {125,126}) {
		const auto text = scenario({key(30,1),key(30,0),key(ctrl,1),key(meta,1),key(25,1)});
		REQUIRE(text.find("press A") != std::string::npos);
		REQUIRE(text.find("CTRL") == std::string::npos);
		REQUIRE(text.find("META") == std::string::npos);
		REQUIRE(text.find("press P") == std::string::npos);
	}
}
TEST_CASE("modifier used earlier is released even when held at termination") {
	const auto text = scenario({key(29,1),key(30,1),key(30,0),key(125,1),key(25,1)});
	REQUIRE(text.find("hold LEFTCTRL") != std::string::npos);
	REQUIRE(text.find("release LEFTCTRL") != std::string::npos);
	REQUIRE(text.find("META") == std::string::npos);
}
TEST_CASE("mouse drag uses image on press and endpoint coordinates on release") {
	const auto text = scenario({point(10,20,"img \"target.png\".left_top()"),button(272,1),
		point(80,90,"img \"must-not-use.png\""),button(272,0)});
	REQUIRE(text.find("mouse move img \"target.png\".left_top()") != std::string::npos);
	REQUIRE(text.find("mouse hold lbtn\n\tmouse move 80 90\n\tmouse release") != std::string::npos);
	REQUIRE(text.find("must-not-use") == std::string::npos);
}
TEST_CASE("middle and right button actions use supported language names") {
	for (auto entry: {std::make_pair(273,"rbtn"),std::make_pair(274,"mbtn")}) {
		const auto text = scenario({point(10,20),button(entry.first,1),button(entry.first,0)});
		REQUIRE(text.find(std::string("mouse hold ")+entry.second) != std::string::npos);
	}
}
TEST_CASE("wheel deltas produce exact tick counts") {
	const auto text = scenario({button(8,-2)});
	REQUIRE(text.find("mouse wheel-down scroll 1\n\tmouse wheel-down scroll 1") != std::string::npos);
}
TEST_CASE("time policy preserves action gaps and can omit delays") {
	std::vector<Event> events{key(30,1,100),key(30,0,150),key(48,1,300),key(48,0,310)};
	const auto text = scenario(events);
	REQUIRE(text.find("sleep 100ms\n\tpress A\n\tsleep 200ms\n\tpress B") != std::string::npos);
	ScenarioOptions o; o.preserve_timing=false;
	REQUIRE(scenario(events,o).find("sleep") == std::string::npos);
}
TEST_CASE("invalid events fail instead of generating misleading scripts") {
	for (const auto& events: std::vector<std::vector<Event>>{
		{key(30,0)}, {key(30,2)}, {key(30,1),key(30,1)}, {key(600,1)}, {key(30,-1)},
		{button(272,1)}, {point(-1,3)}, {point(1,3),button(272,1),button(273,1)},
		{point(1,3),button(272,1),button(273,0)}, {button(6,1)}, {button(8,0)},
		{key(30,1,100),key(30,0,99)}}) REQUIRE_THROWS(scenario(events));
	auto e=key(30,1);e.frame["value"]=1.5;REQUIRE_THROWS(scenario({e}));
	e=key(30,1);e.frame["success"]=1;REQUIRE_THROWS(scenario({e}));
}
TEST_CASE("identifiers and path quoting prevent generated source injection") {
	REQUIRE(valid_identifier("recording_01"));
	for (const auto& name: {"", "9name", "a(){}", "a b", "../file"}) REQUIRE_FALSE(valid_identifier(name));
	ScenarioOptions o;o.macro="x() {";REQUIRE_THROWS(scenario({},o));
	REQUIRE(quote("a b.png")=="\"a b.png\"");
	REQUIRE(quote("a\"b.png")=="\"a\\\"b.png\"");
	REQUIRE_THROWS(quote("${VAR}"));REQUIRE_THROWS(quote("a\nb"));
}
TEST_CASE("publication preserves private assets and the complete scenario") {
	Directory d;std::string assets;
	{ Output out((d.path/"sample.testo").string());assets=out.assets();
	  out.asset("a.png",{1,2,3});out.publish("macro recording() {}\n"); }
	REQUIRE(read(d.path/"sample.testo")=="macro recording() {}\n");
	REQUIRE(fs::file_size(d.path/assets/"a.png")==3);
	REQUIRE(entries(d.path)==2);
	struct stat st{}; REQUIRE(::stat((d.path/assets).c_str(),&st)==0);REQUIRE((st.st_mode&0777)==0700);
}
TEST_CASE("abandoned output removes only its temporary files") {
	Directory d;
	{ Output out((d.path/"sample.testo").string());out.asset("a.png",{1}); }
	REQUIRE(entries(d.path)==0);
}
TEST_CASE("existing file and symlink are never replaced") {
	Directory d;std::ofstream(d.path/"sample.testo")<<"keep";
	REQUIRE_THROWS(Output((d.path/"sample.testo").string()));
	REQUIRE(read(d.path/"sample.testo")=="keep");
	fs::create_symlink("missing",d.path/"link.testo");
	REQUIRE_THROWS(Output((d.path/"link.testo").string()));
	REQUIRE(fs::is_symlink(d.path/"link.testo"));
}
TEST_CASE("late destination appearance rolls back new assets only") {
	Directory d;
	{ Output out((d.path/"sample.testo").string());out.asset("a.png",{1});
	  std::ofstream(d.path/"sample.testo")<<"keep";REQUIRE_THROWS(out.publish("replace")); }
	REQUIRE(read(d.path/"sample.testo")=="keep");REQUIRE(entries(d.path)==1);
}
TEST_CASE("asset traversal and reserved names are rejected") {
	Directory d;
	{ Output out((d.path/"sample.testo").string());
	  REQUIRE_THROWS(out.asset("../outside",{1}));REQUIRE_THROWS(out.asset("scenario.testo",{1}));
	  out.asset("a.png",{1});REQUIRE_THROWS(out.asset("a.png",{2})); }
	REQUIRE(entries(d.path)==0);
}

#include <testo_recorder/Targets.hpp>
TEST_CASE("image targets preserve pixel-accurate offsets at screen edges") {
	stb::Image<stb::RGB> image(100,90,stb::RGB::black());
	image.at(99,89)={255,40,80};
	const auto target=image_target(image,99,89,"assets/target.png");
	REQUIRE(target.x+target.width<=image.w);
	REQUIRE(target.y+target.height<=image.h);
	const auto crop=decode_screenshot(target.png);
	REQUIRE(crop.at(99-target.x,89-target.y)==image.at(99,89));
	REQUIRE(target.selector.find(".move_right(63).move_down(63)")!=std::string::npos);
}
TEST_CASE("ambiguous flat image targets expand to a unique full-screen template") {
	stb::Image<stb::RGB> image(140,110,stb::RGB::black());
	const auto target=image_target(image,70,55,"assets/target.png");
	REQUIRE(target.width==140);REQUIRE(target.height==110);
}
TEST_CASE("invalid screenshots and out-of-bounds positions are rejected") {
	REQUIRE_THROWS(decode_screenshot({}));
	REQUIRE_THROWS(decode_screenshot({1,2,3,4}));
	stb::Image<stb::RGB> image(2,3,stb::RGB::black());
	REQUIRE_THROWS(image_target(image,2,0,"asset.png"));
	REQUIRE_THROWS(image_target(image,-1,0,"asset.png"));
}

TEST_CASE("visual target search honors cancellation before and during scanning") {
    stb::Image<stb::RGB> image(256, 256, {11,22,33});
    REQUIRE_THROWS_WITH(image_target(image, 100, 100, "target.png", [] {
        throw std::runtime_error("session cancelled");
    }), "session cancelled");
    unsigned checks = 0;
    REQUIRE_THROWS_WITH(image_target(image, 100, 100, "target.png", [&] {
        if (++checks == 4) throw std::runtime_error("deadline expired");
    }), "deadline expired");
    REQUIRE(checks == 4);
}
