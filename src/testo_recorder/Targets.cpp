#include "Targets.hpp"
#include "Scenario.hpp"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace recorder {
stb::Image<stb::RGB> decode_screenshot(const std::vector<uint8_t>& bytes) {
	if (bytes.empty() || bytes.size() > 64u*1024u*1024u) throw std::runtime_error("Invalid screenshot byte size");
	int w=0,h=0,c=0;
	if (!stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, &c) ||
		w <= 0 || h <= 0 || uint64_t(w)*uint64_t(h) > 64u*1024u*1024u)
		throw std::runtime_error("Invalid or oversized screenshot dimensions");
	return stb::Image<stb::RGB>(bytes.data(), bytes.size());
}
namespace {
bool unique(const stb::Image<stb::RGB>& image, int x, int y, int w, int h, const std::function<void()>& check) {
	unsigned matches=0;
	for (int cy=0; cy<=image.h-h; ++cy) for (int cx=0; cx<=image.w-w; ++cx) {
		if (check && !(cx % 256)) check();
		if (image.at(cx,cy)!=image.at(x,y) || image.at(cx+w-1,cy)!=image.at(x+w-1,y) ||
			image.at(cx,cy+h-1)!=image.at(x,y+h-1) || image.at(cx+w/2,cy+h/2)!=image.at(x+w/2,y+h/2)) continue;
		bool same=true;
		for (int row=0; row<h && same; ++row)
			same=!std::memcmp(&image.at(cx,cy+row),&image.at(x,y+row),static_cast<size_t>(w)*sizeof(stb::RGB));
		if (same && ++matches>1) return false;
	}
	return matches==1;
}
}
Target image_target(const stb::Image<stb::RGB>& image, int x, int y, const std::string& relative_file, const std::function<void()>& check) {
	if (check) check();
	if (!image.data || image.w<=0 || image.h<=0 || x<0 || y<0 || x>=image.w || y>=image.h)
		throw std::runtime_error("Pointer is outside the screenshot");
	Target result;
	for (int size: {64,128,256,512,std::max(image.w,image.h)}) {
		result.width=std::min(size,image.w); result.height=std::min(size,image.h);
		result.x=std::clamp(x-result.width/2,0,image.w-result.width);
		result.y=std::clamp(y-result.height/2,0,image.h-result.height);
		if (unique(image,result.x,result.y,result.width,result.height,check)) break;
	}
	if (check) check();
	result.png=image.sub_image(result.x,result.y,result.width,result.height).write_png_mem();
	result.selector="img "+quote(relative_file)+".left_top().move_right("+std::to_string(x-result.x)+
		").move_down("+std::to_string(y-result.y)+")";
	return result;
}
}
