#include "UiDetector.hpp"
#include "UiShapeDetector.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <deque>
#include <map>
#include <stdexcept>
#include <vector>

namespace nn {
namespace {
struct RGBKey {
    uint8_t r, g, b;
    bool operator<(const RGBKey& o) const {
        return std::tie(r,g,b) < std::tie(o.r,o.g,o.b);
    }
};
RGBKey quantize(const stb::RGB& p) {
    return {uint8_t(p.r & 0xf8), uint8_t(p.g & 0xf8), uint8_t(p.b & 0xf8)};
}
bool close(const stb::RGB& p, const RGBKey& q) {
    return std::abs(int(p.r)-int(q.r)) <= 20 &&
           std::abs(int(p.g)-int(q.g)) <= 20 &&
           std::abs(int(p.b)-int(q.b)) <= 20;
}
bool button_rect(const stb::Image<stb::RGB>& image, const Rect& text, Rect& result) {
    if (!image.data || text.width() < 3 || text.height() < 3) return false;
    const int margin_x = std::min(160, std::max(24, text.width() * 3));
    const int margin_y = std::min(80, std::max(16, text.height() * 3));
    const int left = std::max(0, text.left - margin_x);
    const int right = std::min(image.w - 1, text.right + margin_x);
    const int top = std::max(0, text.top - margin_y);
    const int bottom = std::min(image.h - 1, text.bottom + margin_y);
    std::map<RGBKey, int> histogram;
    std::vector<std::pair<int,int>> ring;
    for (int gap: {2,3,4,5,6}) {
        for (int x = text.left; x <= text.right; ++x) {
            for (int y: {text.top-gap, text.bottom+gap}) if (y >= top && y <= bottom) {
                histogram[quantize(image.at(x,y))]++; ring.push_back({x,y});
            }
        }
        for (int y = text.top; y <= text.bottom; ++y) {
            for (int x: {text.left-gap, text.right+gap}) if (x >= left && x <= right) {
                histogram[quantize(image.at(x,y))]++; ring.push_back({x,y});
            }
        }
    }
    if (histogram.empty()) return false;
    const auto background = std::max_element(histogram.begin(), histogram.end(),
        [](const auto& a, const auto& b){ return a.second < b.second; })->first;
    const int width = right - left + 1;
    const int height = bottom - top + 1;
    std::vector<uint8_t> visited(static_cast<size_t>(width) * height, 0);
    std::deque<std::pair<int,int>> queue;
    auto push = [&](int x, int y) {
        if (x < left || x > right || y < top || y > bottom) return;
        const size_t index = static_cast<size_t>(y-top) * width + (x-left);
        if (visited[index] || !close(image.at(x,y), background)) return;
        visited[index] = 1; queue.push_back({x,y});
    };
    for (const auto& point: ring) push(point.first, point.second);
    if (queue.empty()) return false;
    int min_x = image.w, min_y = image.h, max_x = -1, max_y = -1;
    size_t count = 0;
    while (!queue.empty()) {
        const auto [x,y] = queue.front(); queue.pop_front();
        min_x = std::min(min_x,x); max_x = std::max(max_x,x);
        min_y = std::min(min_y,y); max_y = std::max(max_y,y); ++count;
        push(x-1,y); push(x+1,y); push(x,y-1); push(x,y+1);
    }
    if (max_x < min_x || max_y < min_y) return false;
    result = {min_x,min_y,max_x,max_y};
    // Plain text on a uniform page background floods to the search crop edge.
    // A button background must be locally enclosed by its own boundary.
    if (result.left <= left || result.right >= right || result.top <= top || result.bottom >= bottom)
        return false;
    if (result.left > text.left-3 || result.right < text.right+3 ||
        result.top > text.top-3 || result.bottom < text.bottom+3) return false;
    // Text buttons are compact controls around their label. A connected
    // application/background region may share the sampled colour, but it is
    // not a button merely because it contains the OCR box.
    if (result.width() > text.width()*4 + 60 || result.height() > text.height()*3 + 24)
        return false;
    if (result.width() < text.width()+6 || result.height() < text.height()+6) return false;
    return count >= static_cast<size_t>(result.width() * result.height() / 3);
}
} // namespace

TextTensor detect_text_buttons(const stb::Image<stb::RGB>* image,
                               const TextTensor& text) {
    TextTensor result;
    if (!image || !image->data) return result;
    for (const auto& line: text.objects) {
        TextLine candidate = line;
        Rect button;
        if (!button_rect(*image, line.rect, button)) continue;
        bool duplicate = false;
        for (const auto& existing: result.objects) {
            const int il = std::max(existing.rect.left, button.left);
            const int it = std::max(existing.rect.top, button.top);
            const int ir = std::min(existing.rect.right, button.right);
            const int ib = std::min(existing.rect.bottom, button.bottom);
            if (ir < il || ib < it) continue;
            const int64_t intersection = int64_t(ir-il+1) * (ib-it+1);
            const int64_t area_a = int64_t(existing.rect.width()) * existing.rect.height();
            const int64_t area_b = int64_t(button.width()) * button.height();
            const int64_t union_area = area_a + area_b - intersection;
            if (union_area > 0 && intersection * 100 >= union_area * 80) { duplicate = true; break; }
        }
        if (duplicate) continue;
        candidate.rect = button;
        result.objects.push_back(std::move(candidate));
    }
    return result;
}

TextTensor find_ui(const stb::Image<stb::RGB>* image, const std::string& type) {
    if (type == "TextButton") return detect_text_buttons(image, find_text(image));
    if (is_shape_ui_type(type)) {
        TextTensor result;
        for (const auto& rect: find_shape_ui(image, type)) {
            TextLine line; line.rect = rect; result.objects.push_back(std::move(line));
        }
        return result;
    }
    throw std::runtime_error(type + " type not presented in ui types recognition model");
}
} // namespace nn
