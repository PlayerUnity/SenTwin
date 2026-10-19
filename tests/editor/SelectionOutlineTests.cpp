#include "editor/SelectionOutline.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

void check(bool value,const char* message) {
    if(!value) { std::fprintf(stderr,"Outline: %s\n",message); std::exit(1); }
}
int main() {
    using namespace nexus::editor;
    const auto a=GameObjectId::from_string("selected-object");
    const auto b=GameObjectId::from_string("other-object");
    check(!OutlineSelection{}.matches(a,0),"empty selection has no outline");
    check(OutlineSelection{a}.matches(a,3),"object selects all its model nodes");
    check(!OutlineSelection{a}.matches(b,3),"other object excluded");
    const std::array<uint32_t,4> parents{UINT32_MAX,0,1,0};
    check(OutlineSelection{a,1}.matches(a,2,parents),"selected node includes descendants");
    check(!OutlineSelection{a,1}.matches(a,3,parents),"sibling excluded");
    const std::array<uint32_t,2> cycle{1,0};
    check(!OutlineSelection{a,9}.matches(a,0,cycle),"bad hierarchy terminates");
    std::vector<uint8_t> mask(81,0);
    // An L-shaped model: its empty upper-right corner must not produce a box.
    for(int y=2;y<7;++y) mask[size_t(y)*9+2]=1;
    for(int x=2;x<7;++x) mask[6*9+x]=1;
    check(outline_edge(mask,9,9,3,3,1),"follows actual vertical silhouette");
    check(!outline_edge(mask,9,9,6,2,1),"not a projected bounding rectangle");
    check(!outline_edge(mask,9,9,2,3,2),"never paints selected surface interior");
    check(!outline_edge(mask,9,9,8,0,2),"does not wrap opposite viewport edges");
    check(!outline_edge(mask,0,9,0,0),"zero size safe");
    check(!outline_edge({},9,9,0,0),"invalid mask safe");
    std::vector<uint8_t> empty(81,0);
    check(!outline_edge(empty,9,9,4,4),"deselect leaves no outline");
    mask.assign(81,0); mask[4*9+4]=1;
    check(outline_edge(mask,9,9,6,4),"two render-pixel width");
    check(!outline_edge(mask,9,9,6,6),"round dilation kernel");
    std::puts("Selection outline identity and silhouette tests passed");
}
