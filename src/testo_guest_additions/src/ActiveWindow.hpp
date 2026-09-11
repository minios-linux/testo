#pragma once

#include <cstdint>
#include <string>


struct ActiveWindowGeometry {
	int32_t x = 0;
	int32_t y = 0;
	uint32_t width = 0;
	uint32_t height = 0;
};

ActiveWindowGeometry get_active_window_geometry();

// Returns root-relative pointer coordinates, or false without an X11 display.
bool get_pointer_position(int32_t& x, int32_t& y);
