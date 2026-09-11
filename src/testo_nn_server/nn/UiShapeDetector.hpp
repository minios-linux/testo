#pragma once

#include "Rect.hpp"
#include <stb/Image.hpp>
#include <string>
#include <vector>

namespace nn {

std::vector<Rect> find_shape_ui(const stb::Image<stb::RGB>* image,
                                const std::string& type);

bool is_shape_ui_type(const std::string& type);

} // namespace nn
