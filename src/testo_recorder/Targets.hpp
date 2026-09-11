#pragma once
#include <stb/Image.hpp>
#include <string>
#include <functional>
#include <vector>
namespace recorder {
struct Target {
	std::vector<uint8_t> png;
	std::string selector;
	int x = 0, y = 0, width = 0, height = 0;
};
stb::Image<stb::RGB> decode_screenshot(const std::vector<uint8_t>& bytes);
Target image_target(const stb::Image<stb::RGB>& image, int x, int y, const std::string& relative_file,
    const std::function<void()>& check = {});
}
