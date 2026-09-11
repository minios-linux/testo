#include <catch.hpp>
#include "../UiDetector.hpp"
#include <cmath>
#include <functional>

namespace {
void fill_rect(stb::Image<stb::RGB>& image, int l, int t, int r, int b, stb::RGB color) {
    for (int y=t; y<=b; ++y) for (int x=l; x<=r; ++x) image.at(x,y)=color;
}
void line(stb::Image<stb::RGB>& image, int x0,int y0,int x1,int y1, stb::RGB color, int width=2) {
    int dx=std::abs(x1-x0),sx=x0<x1?1:-1,dy=-std::abs(y1-y0),sy=y0<y1?1:-1,err=dx+dy;
    while(true){
        for(int y=y0-width/2;y<=y0+width/2;++y)for(int x=x0-width/2;x<=x0+width/2;++x)
            if(x>=0&&y>=0&&x<image.w&&y<image.h)image.at(x,y)=color;
        if(x0==x1&&y0==y1) break;
        int e2=2*err;
        if(e2>=dy){err+=dy;x0+=sx;}
        if(e2<=dx){err+=dx;y0+=sy;}
    }
}
void outline(stb::Image<stb::RGB>& image,int l,int t,int r,int b,stb::RGB c,int width=2){
    for(int i=0;i<width;++i){line(image,l+i,t+i,r-i,t+i,c);line(image,l+i,b-i,r-i,b-i,c);
        line(image,l+i,t+i,l+i,b-i,c);line(image,r-i,t+i,r-i,b-i,c);}
}
stb::Image<stb::RGB> canvas(){ return {240,160,{245,245,245}}; }
}

TEST_CASE("open UI detector expands a text box to its compact button region") {
    stb::Image<stb::RGB> image(320, 180, {25, 30, 38});
    for (int y = 60; y <= 120; ++y) for (int x = 100; x <= 220; ++x)
        image.at(x, y) = {35, 145, 80};
    nn::TextTensor text;
    nn::TextLine label; label.rect = {135, 78, 185, 101}; text.objects.push_back(label);
    auto buttons = nn::detect_text_buttons(&image, text);
    REQUIRE(buttons.size() == 1);
    REQUIRE(buttons.objects[0].rect.left == 100);
    REQUIRE(buttons.objects[0].rect.top == 60);
    REQUIRE(buttons.objects[0].rect.right == 220);
    REQUIRE(buttons.objects[0].rect.bottom == 120);
}

TEST_CASE("open UI detector rejects an unbounded plain-text background") {
    stb::Image<stb::RGB> image(320, 180, {25, 30, 38});
    nn::TextTensor text;
    nn::TextLine label; label.rect = {120, 75, 190, 100}; text.objects.push_back(label);
    REQUIRE(nn::detect_text_buttons(&image, text).size() == 0);
}

TEST_CASE("open UI detector deduplicates OCR boxes belonging to one button") {
    stb::Image<stb::RGB> image(320, 180, {25, 30, 38});
    fill_rect(image, 100, 60, 220, 120, {35,145,80});
    nn::TextTensor text;
    nn::TextLine a; a.rect={132,78,188,101}; text.objects.push_back(a);
    nn::TextLine b; b.rect={136,80,184,100}; text.objects.push_back(b);
    REQUIRE(nn::detect_text_buttons(&image, text).size() == 1);
}

TEST_CASE("open UI detector rejects unknown reference class names explicitly") {
    stb::Image<stb::RGB> image(32,32,{255,255,255});
    REQUIRE_THROWS(nn::find_ui(&image, "NotAReferenceClass"));
}
TEST_CASE("open shape UI detector exposes every non-text reference class") {
    const stb::RGB ink{20,20,20}, face{225,225,225};
    auto check = [&](const std::string& type,
                     const std::function<void(stb::Image<stb::RGB>&)>& draw) {
        auto image = canvas(); draw(image);
        INFO(type);
        REQUIRE(nn::find_ui(&image, type).size() >= 1);
    };
    check("ButtonAdd", [&](auto& im){
        fill_rect(im,85,45,155,115,face); outline(im,85,45,155,115,ink,2);
        line(im,120,60,120,100,ink,5); line(im,100,80,140,80,ink,5);
    });
    check("ButtonCloseRemove", [&](auto& im){
        fill_rect(im,85,45,155,115,face); outline(im,85,45,155,115,ink,2);
        line(im,102,62,138,98,ink,5); line(im,138,62,102,98,ink,5);
    });
    check("Checkbox_Inactive", [&](auto& im){ outline(im,100,60,140,100,ink,3); });
    check("Checkbox_Active", [&](auto& im){
        outline(im,100,60,140,100,ink,3); line(im,107,80,117,91,ink,5); line(im,117,91,134,68,ink,5);
    });
    auto circle = [&](auto& im,int cx,int cy,int r){
        constexpr double pi=3.14159265358979323846; int px=cx+r,py=cy;
        for(int deg=5;deg<=360;deg+=5){double a=deg*pi/180.0;int x=std::lround(cx+r*std::cos(a)),y=std::lround(cy+r*std::sin(a));line(im,px,py,x,y,ink,3);px=x;py=y;}
    };
    check("IconSearch", [&](auto& im){ circle(im,112,72,18); line(im,125,85,146,106,ink,5); });
    check("IconRefresh", [&](auto& im){
        circle(im,120,80,24); fill_rect(im,88,78,113,112,{245,245,245});
        line(im,137,57,149,60,ink,4); line(im,149,60,140,70,ink,4);
    });
    check("Arrow", [&](auto& im){
        line(im,92,80,148,80,ink,6); line(im,92,80,112,60,ink,6); line(im,92,80,112,100,ink,6);
    });
    check("BidirectionalCounter", [&](auto& im){
        fill_rect(im,70,45,170,115,face); outline(im,70,45,170,115,ink,2);
        line(im,86,78,101,62,ink,4); line(im,86,78,101,94,ink,4);
        line(im,154,82,139,66,ink,4); line(im,154,82,139,98,ink,4);
    });
}
