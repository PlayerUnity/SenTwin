#pragma once
#include "UIRectLayout.h"
#include <array>
#include <span>
#include <vector>

namespace sentwin::runtime::ui {
// Pixel-space rigid affine transform; positive degrees rotate clockwise in Y-down UI.
struct UiTransform2D {
    UiVec2 x{1,0}, y{0,1}, offset{};
    UiVec2 apply(UiVec2 p) const { return {x.x*p.x+y.x*p.y+offset.x,x.y*p.x+y.y*p.y+offset.y}; }
    UiVec2 inverse(UiVec2 p) const { p={p.x-offset.x,p.y-offset.y}; return {p.x*x.x+p.y*x.y,p.x*y.x+p.y*y.y}; }
    bool operator==(const UiTransform2D&) const = default;
};
inline UiTransform2D ui_compose(UiTransform2D a, UiTransform2D b) {
    return {{a.x.x*b.x.x+a.y.x*b.x.y,a.x.y*b.x.x+a.y.y*b.x.y},
        {a.x.x*b.y.x+a.y.x*b.y.y,a.x.y*b.y.x+a.y.y*b.y.y},a.apply(b.offset)};
}
inline UiTransform2D ui_rotation(float degrees, UiVec2 pivot) {
    const float rad=std::remainder(degrees,360.f)*.0174532925199433f;
    const float c=std::cos(rad),s=std::sin(rad);
    return {{c,s},{-s,c},{pivot.x-c*pivot.x+s*pivot.y,pivot.y-s*pivot.x-c*pivot.y}};
}
inline std::array<UiVec2,4> ui_corners(UiCalculatedRect r, UiTransform2D t={}) {
    return {t.apply(r.min),t.apply({r.min.x+r.size.x,r.min.y}),
        t.apply({r.min.x+r.size.x,r.min.y+r.size.y}),t.apply({r.min.x,r.min.y+r.size.y})};
}
inline float ui_cross(UiVec2 a,UiVec2 b,UiVec2 p) { return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x); }
inline std::vector<UiVec2> ui_clip_polygon(std::span<const UiVec2> subject,std::span<const UiVec2> clip) {
    std::vector<UiVec2> result(subject.begin(),subject.end()),next;
    if (clip.size()<3) return {};
    for (std::size_t i=0;i<clip.size() && !result.empty();++i) {
        const auto a=clip[i],b=clip[(i+1)%clip.size()]; next.clear();
        auto prev=result.back(); float dp=ui_cross(a,b,prev);
        for (auto p:result) {
            const float d=ui_cross(a,b,p);
            if ((d>=0)!=(dp>=0)) { const float u=dp/(dp-d); next.push_back({prev.x+(p.x-prev.x)*u,prev.y+(p.y-prev.y)*u}); }
            if (d>=0) next.push_back(p);
            prev=p; dp=d;
        }
        result.swap(next);
    }
    return result;
}
inline UiCalculatedRect ui_polygon_bounds(std::span<const UiVec2> p) {
    if (p.empty()) return {};
    auto lo=p.front(),hi=lo;
    for (auto v:p) { lo.x=std::min(lo.x,v.x); lo.y=std::min(lo.y,v.y); hi.x=std::max(hi.x,v.x); hi.y=std::max(hi.y,v.y); }
    return {lo,{hi.x-lo.x,hi.y-lo.y}};
}
inline bool ui_polygon_contains(std::span<const UiVec2> p,UiVec2 point) {
    if (p.size()<3) return false;
    for (std::size_t i=0;i<p.size();++i) if (ui_cross(p[i],p[(i+1)%p.size()],point)<-.0001f) return false;
    return true;
}
struct UiGeometryVertex { UiVec2 pixel{},uv{}; };
inline std::vector<UiGeometryVertex> ui_clipped_quad(UiCalculatedRect rect,UiTransform2D transform,
    std::span<const UiVec2> polygon,UiCalculatedRect clip) {
    if (rect.size.x<=0 || rect.size.y<=0 || clip.size.x<=0 || clip.size.y<=0) return {};
    const auto corners=ui_corners(rect,transform),fallback=ui_corners(clip);
    const auto clipped=ui_clip_polygon(corners,polygon.empty()?std::span<const UiVec2>(fallback):polygon);
    std::vector<UiGeometryVertex> out; out.reserve(clipped.size());
    for (auto p:clipped) { const auto local=transform.inverse(p); out.push_back({p,{(local.x-rect.min.x)/rect.size.x,(local.y-rect.min.y)/rect.size.y}}); }
    return out;
}
} // namespace sentwin::runtime::ui
