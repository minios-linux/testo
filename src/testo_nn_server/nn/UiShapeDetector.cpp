#include "UiShapeDetector.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <set>
#include <utility>

namespace nn {
namespace {
constexpr int N = 32;
using Mask = std::array<uint8_t, N*N>;

int color_distance(const stb::RGB& a, const stb::RGB& b) {
    return std::max({std::abs(int(a.r)-int(b.r)),
                     std::abs(int(a.g)-int(b.g)),
                     std::abs(int(a.b)-int(b.b))});
}

bool edge_at(const stb::Image<stb::RGB>& image, int x, int y) {
    if (x <= 0 || y <= 0 || x + 1 >= image.w || y + 1 >= image.h) return false;
    const auto& p = image.at(x,y);
    return color_distance(p, image.at(x+1,y)) >= 42 ||
           color_distance(p, image.at(x-1,y)) >= 42 ||
           color_distance(p, image.at(x,y+1)) >= 42 ||
           color_distance(p, image.at(x,y-1)) >= 42;
}
std::vector<Rect> edge_components(const stb::Image<stb::RGB>& image) {
    const int w = image.w, h = image.h;
    std::vector<uint8_t> edges(size_t(w)*h, 0), connected(size_t(w)*h, 0);
    for (int y=1; y<h-1; ++y) for (int x=1; x<w-1; ++x)
        if (edge_at(image,x,y)) edges[size_t(y)*w+x]=1;

    // Dilation is used only for connectivity; scoring uses original edges.
    constexpr int radius = 4;
    for (int y=0; y<h; ++y) for (int x=0; x<w; ++x) if (edges[size_t(y)*w+x])
        for (int dy=-radius; dy<=radius; ++dy) for (int dx=-radius; dx<=radius; ++dx) {
            int nx=x+dx, ny=y+dy;
            if (nx>=0 && nx<w && ny>=0 && ny<h) connected[size_t(ny)*w+nx]=1;
        }

    std::vector<uint8_t> seen(size_t(w)*h,0);
    std::vector<Rect> result;
    for (int sy=0; sy<h; ++sy) for (int sx=0; sx<w; ++sx) {
        size_t start=size_t(sy)*w+sx;
        if (!connected[start] || seen[start]) continue;
        std::deque<std::pair<int,int>> q; q.push_back({sx,sy}); seen[start]=1;
        int l=w,t=h,r=-1,b=-1; size_t edge_count=0, pixels=0;
        while(!q.empty()) {
            auto [x,y]=q.front();q.pop_front();++pixels;
            if (edges[size_t(y)*w+x]) { l=std::min(l,x);r=std::max(r,x);t=std::min(t,y);b=std::max(b,y);++edge_count; }
            for (auto [dx,dy]: std::array<std::pair<int,int>,4>{{{1,0},{-1,0},{0,1},{0,-1}}}) {
                int nx=x+dx,ny=y+dy; if(nx<0||nx>=w||ny<0||ny>=h) continue;
                size_t n=size_t(ny)*w+nx; if(connected[n]&&!seen[n]){seen[n]=1;q.push_back({nx,ny});}
            }
        }
        if (r<l || b<t || edge_count<8) continue;
        int cw=r-l+1,ch=b-t+1;
        if (cw<8 || ch<8 || cw>220 || ch>180) continue;
        if (int64_t(cw)*ch > 30000) continue;
        result.push_back({std::max(0,l-3),std::max(0,t-3),std::min(w-1,r+3),std::min(h-1,b+3)});
    }
    return result;
}
Mask normalized_edges(const stb::Image<stb::RGB>& image, const Rect& box) {
    Mask result{};
    const int bw=std::max(1,box.width()), bh=std::max(1,box.height());
    for (int gy=0; gy<N; ++gy) for (int gx=0; gx<N; ++gx) {
        int x0=box.left + gx*bw/N, x1=box.left + (gx+1)*bw/N;
        int y0=box.top + gy*bh/N, y1=box.top + (gy+1)*bh/N;
        x1=std::max(x0+1,x1); y1=std::max(y0+1,y1);
        bool found=false;
        for(int y=y0; y<std::min(y1,image.h)&&!found; ++y)
            for(int x=x0; x<std::min(x1,image.w); ++x)
                if(edge_at(image,x,y)){found=true;break;}
        result[size_t(gy)*N+gx]=found;
    }
    return result;
}

void set(Mask& m,int x,int y){ if(x>=0&&x<N&&y>=0&&y<N)m[size_t(y)*N+x]=1; }
void line(Mask& m, int x0, int y0, int x1, int y1, int width=1) {
    int dx=std::abs(x1-x0), sx=x0<x1?1:-1;
    int dy=-std::abs(y1-y0), sy=y0<y1?1:-1, err=dx+dy;
    while (true) {
        for (int yy=y0-width/2; yy<=y0+width/2; ++yy)
            for (int xx=x0-width/2; xx<=x0+width/2; ++xx) set(m,xx,yy);
        if (x0==x1 && y0==y1) break;
        int e2=2*err;
        if (e2>=dy) { err+=dy; x0+=sx; }
        if (e2<=dx) { err+=dx; y0+=sy; }
    }
}
void rect(Mask& m,int l,int t,int r,int b,int width=1){
    for(int i=0;i<width;++i){line(m,l+i,t+i,r-i,t+i);line(m,l+i,b-i,r-i,b-i);line(m,l+i,t+i,l+i,b-i);line(m,r-i,t+i,r-i,b-i);}
}
void circle(Mask& m,int cx,int cy,int r,int width=1){
    constexpr double pi=3.14159265358979323846;int px=cx+r,py=cy;
    for(int deg=3;deg<=360;deg+=3){double a=deg*pi/180.0;int x=std::lround(cx+r*std::cos(a)),y=std::lround(cy+r*std::sin(a));line(m,px,py,x,y,width);px=x;py=y;}
}
Mask dilate(const Mask& input, int radius=1) {
    Mask out{};
    for (int y=0; y<N; ++y) for (int x=0; x<N; ++x) {
        if (!input[size_t(y)*N+x]) continue;
        for (int dy=-radius; dy<=radius; ++dy)
            for (int dx=-radius; dx<=radius; ++dx) set(out,x+dx,y+dy);
    }
    return out;
}

double match_score(const Mask& candidate, const Mask& templ) {
    auto cd=dilate(candidate,1), td=dilate(templ,1);
    int nt=0, nc=0, ht=0, hc=0;
    for (size_t i=0; i<candidate.size(); ++i) {
        if (templ[i]) { ++nt; if (cd[i]) ++ht; }
        if (candidate[i]) { ++nc; if (td[i]) ++hc; }
    }
    if (!nt || !nc) return 0.0;
    double recall=double(ht)/nt, precision=double(hc)/nc;
    return recall*0.72 + precision*0.28;
}
Mask with_border(Mask m){ rect(m,2,2,29,29,1); return m; }
std::vector<Mask> templates_for(const std::string& type) {
    std::vector<Mask> out;
    auto add=[&](Mask m,bool border=false){out.push_back(border?with_border(m):m);};
    if(type=="ButtonAdd"){
        Mask m{};line(m,16,8,16,24,3);line(m,8,16,24,16,3);add(m);
    } else if(type=="ButtonCloseRemove"){
        Mask x{};line(x,9,9,23,23,3);line(x,23,9,9,23,3);add(x);
        Mask minus{};line(minus,8,16,24,16,3);add(minus);
    } else if(type=="Checkbox_Inactive"){
        Mask m{};rect(m,5,5,26,26,2);add(m);
    } else if(type=="Checkbox_Active"){
        Mask m{};rect(m,5,5,26,26,2);line(m,9,16,14,22,3);line(m,14,22,24,9,3);add(m);
    } else if(type=="IconSearch"){
        Mask m{};circle(m,13,13,8,2);line(m,19,19,27,27,3);add(m);
    } else if(type=="IconRefresh"){
        Mask m{};circle(m,16,16,10,2);line(m,23,7,28,9,2);line(m,28,9,24,14,2);add(m);
    } else if(type=="Arrow"){
        for(int dir=0;dir<4;++dir){Mask m{};
            if(dir==0){line(m,7,16,25,16,4);line(m,7,16,14,9,4);line(m,7,16,14,23,4);}
            if(dir==1){line(m,7,16,25,16,4);line(m,25,16,18,9,4);line(m,25,16,18,23,4);}
            if(dir==2){line(m,16,7,16,25,4);line(m,16,7,9,14,4);line(m,16,7,23,14,4);}
            if(dir==3){line(m,16,7,16,25,4);line(m,16,25,9,18,4);line(m,16,25,23,18,4);}add(m);}
        // Filled arrows expose their perimeter rather than a centre-line skeleton.
        Mask left{}; std::array<std::pair<int,int>,7> p{{{3,16},{16,4},{16,10},{29,10},{29,22},{16,22},{16,28}}};
        for(size_t i=0;i<p.size();++i) line(left,p[i].first,p[i].second,p[(i+1)%p.size()].first,p[(i+1)%p.size()].second,2);
        add(left);
        Mask right{}; for(size_t i=0;i<p.size();++i) line(right,N-1-p[i].first,p[i].second,N-1-p[(i+1)%p.size()].first,p[(i+1)%p.size()].second,2); add(right);
    } else if(type=="BidirectionalCounter"){
        Mask h{};line(h,5,11,12,5,3);line(h,5,11,12,17,3);line(h,27,21,20,15,3);line(h,27,21,20,27,3);add(h);add(h,true);
        Mask v{};line(v,11,5,5,12,3);line(v,11,5,17,12,3);line(v,21,27,15,20,3);line(v,21,27,27,20,3);add(v);add(v,true);
    }
    return out;
}

bool duplicate_rect(const std::vector<Rect>& items,const Rect& box){
    for(const auto& a:items){int l=std::max(a.left,box.left),t=std::max(a.top,box.top),r=std::min(a.right,box.right),b=std::min(a.bottom,box.bottom);if(r<l||b<t)continue;
        int64_t inter=int64_t(r-l+1)*(b-t+1),aa=int64_t(a.width())*a.height(),ab=int64_t(box.width())*box.height();
        const int64_t smaller = std::min(aa, ab);
        if(inter*100 >= (aa+ab-inter)*70 || inter*100 >= smaller*85)return true;}
    return false;
}
} // namespace

bool is_shape_ui_type(const std::string& type) {
    static const std::set<std::string> types = {
        "Arrow", "BidirectionalCounter", "ButtonAdd", "ButtonCloseRemove",
        "Checkbox_Active", "Checkbox_Inactive", "IconRefresh", "IconSearch"
    };
    return types.count(type) != 0;
}

std::vector<Rect> find_shape_ui(const stb::Image<stb::RGB>* image,
                                const std::string& type) {
    std::vector<Rect> result;
    if (!image || !image->data || !is_shape_ui_type(type)) return result;
    const auto templates = templates_for(type);
    for (const auto& box: edge_components(*image)) {
        const auto mask = normalized_edges(*image, box);
        double best = 0.0;
        for (const auto& templ: templates) best = std::max(best, match_score(mask, templ));
        const double ratio = double(std::max(box.width(), box.height())) /
                             std::max(1, std::min(box.width(), box.height()));
        int horizontal=0, vertical=0, diag_a=0, diag_b=0, corners=0;
        for (int y=0; y<N; ++y) for (int x=0; x<N; ++x) if (mask[size_t(y)*N+x]) {
            if (y>=14 && y<=17 && x>=6 && x<=25) ++horizontal;
            if (x>=14 && x<=17 && y>=6 && y<=25) ++vertical;
            if (std::abs(x-y)<=2) ++diag_a;
            if (std::abs((x+y)-(N-1))<=2) ++diag_b;
            if ((x<7||x>24) && (y<7||y>24)) ++corners;
        }
        if (type == "Arrow" && (ratio < 1.15 || ratio > 1.55)) continue;
        if (type == "BidirectionalCounter" && ratio < 1.35) continue;
        if ((type == "ButtonAdd" || type == "ButtonCloseRemove") && ratio > 1.45) continue;
        if (type == "IconRefresh" && (ratio > 1.25 || corners > 24)) continue;
        if (type == "IconSearch" && (ratio > 1.35 || corners > 60)) continue;
        if (type == "ButtonCloseRemove") {
            const bool x_shape = diag_a >= 30 && diag_b >= 30 &&
                                 horizontal < 35 && vertical < 35 &&
                                 std::abs(diag_a - diag_b) <= 15;
            const bool minus_shape = horizontal >= 10 && vertical < 8;
            if (!x_shape && !minus_shape) continue;
        }

        double threshold = 0.62;
        if (type == "Arrow" || type == "IconRefresh") threshold = 0.56;
        if (type == "IconSearch") threshold = 0.66;
        if (type == "BidirectionalCounter") threshold = 0.55;
        if (type == "Checkbox_Active" || type == "Checkbox_Inactive") {
            if (box.width() > 72 || box.height() > 72 || ratio > 1.25) continue;
            int inner = 0, border = 0, border_total = 0;
            for (int y=0; y<N; ++y) for (int x=0; x<N; ++x) {
                if (x>=9 && x<=22 && y>=9 && y<=22) inner += mask[size_t(y)*N+x] != 0;
                if (x<=4 || x>=27 || y<=4 || y>=27) { ++border_total; border += mask[size_t(y)*N+x] != 0; }
            }
            if (border * 100 < border_total * 18) continue;
            if (type == "Checkbox_Active" && inner < 12) continue;
            if (type == "Checkbox_Inactive" && inner >= 12) continue;
        }
        if (best < threshold) continue;
        if (!duplicate_rect(result, box)) result.push_back(box);
    }
    return result;
}

} // namespace nn
