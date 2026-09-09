#pragma once

#include <cstdint>

struct ActiveWindowGeometry {
	int32_t x = 0;
	int32_t y = 0;
	uint32_t width = 0;
	uint32_t height = 0;
};

ActiveWindowGeometry get_active_window_geometry();
