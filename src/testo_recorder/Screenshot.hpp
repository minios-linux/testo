#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
namespace recorder {
// A separate helper process bounds even a stalled libvirt screenshot RPC.
std::vector<uint8_t> screenshot(const std::string& uri, const std::string& vm,
	const std::function<void()>& check_cancelled);
int screenshot_helper(const std::string& uri, const std::string& vm);
}
