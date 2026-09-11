#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace recorder {
// Private staging, no-clobber publication, and descriptor-relative cleanup.
class Output {
public:
	explicit Output(const std::string& scenario_path);
	~Output();
	Output(const Output&) = delete;
	Output& operator=(const Output&) = delete;
	const std::string& assets() const { return asset_name; }
	void asset(const std::string& name, const std::vector<uint8_t>& data);
	void publish(const std::string& scenario);
private:
	void write(const std::string& name, const uint8_t* data, size_t size);
	int parent = -1, stage = -1;
	std::string filename, temporary, asset_name;
	std::vector<std::string> files;
	size_t bytes_written = 0;
	bool renamed = false, published = false;
};
}
