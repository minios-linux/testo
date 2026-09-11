#pragma once
#include "TextTensor.hpp"
#include <stb/Image.hpp>
#include <string>

namespace nn {
// Open UI detector. It intentionally uses only the text models already tracked
// by this repository; no external UI-detector weights are required.
TextTensor detect_text_buttons(const stb::Image<stb::RGB>* image,
                               const TextTensor& text);
TextTensor find_ui(const stb::Image<stb::RGB>* image,
                   const std::string& type);
}
