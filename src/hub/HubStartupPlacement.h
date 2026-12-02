#pragma once
#include <algorithm>
#include <cmath>
namespace sentwin::hub {
struct StartupPlacement { int x,y,width,height; float scale; };
inline StartupPlacement startup_placement(int x,int y,int width,int height,float dpi,bool failed) {
    if(!std::isfinite(dpi) || dpi<=0) dpi=1;
    const float logical_height=failed?560.f:420.f;
    const float scale=std::max(.1f,std::min({dpi,std::max(1,width-32)/420.f,std::max(1,height-32)/logical_height}));
    const int w=int(420*scale),h=int(logical_height*scale);
    return {x+(width-w)/2,y+(height-h)/2,w,h,scale};
}
}
