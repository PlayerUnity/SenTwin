#include "editor/HierarchyInteraction.h"
#include <cstdlib>
#include <cstdio>
using namespace sentwin::editor;
static void check(bool ok,const char* what) {if(!ok){std::fprintf(stderr,"%s\n",what);std::exit(1);}}
int main() {
    std::vector<GameObjectId> order;
    for(int i=0;i<1000;++i) order.push_back(GameObjectId::from_string("object-"+std::to_string(i)));
    EditorSelection selection; GameObjectId anchor;
    hierarchy_select_click(selection,order,anchor,order[10],false,false);
    check(selection.size()==1&&selection.primary_id()==order[10]&&anchor==order[10],"Single click and anchor");
    hierarchy_select_click(selection,order,anchor,order[900],false,true);
    check(selection.size()==891&&selection.primary_id()==order[900]&&anchor==order[10],"Range across clipped screens");
    hierarchy_select_click(selection,order,anchor,order[20],false,true);
    check(selection.size()==11&&anchor==order[10],"Repeated Shift retains anchor");
    hierarchy_select_click(selection,order,anchor,order[999],true,false);
    check(selection.size()==12&&selection.primary_id()==order[999],"Ctrl adds primary");
    hierarchy_select_context(selection,order[15]);
    check(selection.size()==12&&selection.primary_id()==order[15],"Context preserves selected set and retargets primary");
    hierarchy_select_context(selection,order[500]);
    check(selection.size()==1&&selection.primary_id()==order[500],"Context unselected replaces set");
    hierarchy_select_click(selection,order,anchor,order[500],true,false);
    check(selection.empty(),"Ctrl removes selection");
    const auto hidden=GameObjectId::from_string("collapsed-child");
    anchor=hidden;
    hierarchy_select_click(selection,{order[0],order[1],order[2]},anchor,order[2],false,true);
    check(selection.size()==1&&!selection.contains(hidden),"Collapsed/missing anchor fallback");
    selection.select_model_node(order[1],7);
    hierarchy_select_context(selection,order[1]);
    check(!selection.model_node()&&selection.size()==1,"Owner context leaves source selection explicitly");
    std::vector<HierarchyNavigationRow> rows{{order[0],0,0,false,true,false},{order[1],0,0,false,true,true},
        {order[1],0,1,true,true,true},{order[1],7,2,true,false,false},{order[2],0,0,false,false,false}};
    check(hierarchy_navigate(rows,0,HierarchyDirection::Right).expanded==true,"Right expands");
    check(hierarchy_navigate(rows,1,HierarchyDirection::Right).selected==2,"Right first child");
    check(hierarchy_navigate(rows,3,HierarchyDirection::Left).selected==2,"Left source parent");
    check(hierarchy_navigate(rows,2,HierarchyDirection::Left).expanded==false,"Left collapses");
    check(hierarchy_navigate(rows,4,HierarchyDirection::Up).selected==3,"Up traverses visible source");
    check(hierarchy_navigate(rows,0,HierarchyDirection::Left).selected==std::nullopt,"Root left no change");
    check(hierarchy_navigate({},0,HierarchyDirection::Down).selected==std::nullopt,"Empty safe");
    HierarchyKeyboardContext c{true,true};check(hierarchy_keyboard_allowed(c),"Focused routed keyboard");
    c.focused=false;check(!hierarchy_keyboard_allowed(c),"Hover alone has no keyboard authority");c.focused=true;
    c.text_input=true;check(!hierarchy_keyboard_allowed(c),"Text owns keyboard");c.text_input=false;
    c.active_item=true;check(!hierarchy_keyboard_allowed(c),"Active widget owns keyboard");c.active_item=false;
    c.popup=true;check(!hierarchy_keyboard_allowed(c),"Popup owns keyboard");c.popup=false;
    c.renaming=true;check(!hierarchy_keyboard_allowed(c),"Rename owns keyboard");c.renaming=false;
    c.routed=false;check(!hierarchy_keyboard_allowed(c),"Router rejects");c.routed=true;
    c.application_focused=false;check(!hierarchy_keyboard_allowed(c),"App focus lost");
}
