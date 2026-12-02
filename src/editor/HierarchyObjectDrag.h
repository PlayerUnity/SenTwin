#pragma once
#include "IEditorCommand.h"
#include "HierarchyReparentDropPolicy.h"
#include <nlohmann/json.hpp>
#include <cstring>
#include <vector>
#include <unordered_set>

namespace sentwin::editor {
inline constexpr const char* kHierarchyObjectDragPayload="EDITOR_HIERARCHY_OBJECTS_V1";
struct HierarchyObjectDrag {
    EditorCommandScope scope;
    std::vector<GameObjectId> roots;
};
inline std::string encode_hierarchy_drag(const HierarchyObjectDrag& value) {
    nlohmann::json ids=nlohmann::json::array();
    for(const auto& id:value.roots) ids.push_back(id.value());
    return nlohmann::json{{"version",1},{"project",value.scope.project_uuid},
        {"scene",value.scope.scene_identity},{"generation",value.scope.scene_generation},{"roots",ids}}.dump();
}
inline std::optional<HierarchyObjectDrag> decode_hierarchy_drag(const void* data,int size,const EditorCommandScope& scope) {
    if(!data || size<2 || size>1024*1024 || !scope.valid()) return {};
    const auto* bytes=static_cast<const char*>(data);
    if(bytes[size-1]!='\0' || std::memchr(bytes,0,size-1))return {};
    try {
        const auto doc=nlohmann::json::parse(bytes,bytes+size-1);
        HierarchyObjectDrag result{{doc.at("project").get<std::string>(),doc.at("scene").get<std::string>(),
            doc.at("generation").get<uint64_t>()},{}};
        if(doc.at("version")!=1 || result.scope!=scope || !doc.at("roots").is_array() ||
            doc.at("roots").empty() || doc.at("roots").size()>4096) return {};
        std::unordered_set<GameObjectId> unique;
        for(const auto& item:doc.at("roots")) {
            const auto text=item.get<std::string>();
            if(text.empty() || text.size()>128) return {};
            auto id=GameObjectId::from_string(text);
            if(!unique.insert(id).second)return {};
            result.roots.push_back(std::move(id));
        }
        return result;
    }catch(...){return {};}
}
template<class Parent>
std::vector<GameObjectId> hierarchy_drag_roots(const std::vector<GameObjectId>& selected,
    const std::vector<GameObjectId>& full_order,Parent parent) {
    std::unordered_set<GameObjectId> selection(selected.begin(),selected.end());
    std::vector<GameObjectId> roots;
    for(const auto& id:full_order) if(selection.contains(id)) {
        bool nested=false;auto ancestor=parent(id);std::unordered_set<GameObjectId> visited;
        while(ancestor.valid()) {
            if(!visited.insert(ancestor).second){nested=true;break;}
            if(selection.contains(ancestor)){nested=true;break;}
            ancestor=parent(ancestor);
        }
        if(!nested) roots.push_back(id);
    }
    return roots;
}
struct HierarchyBatchDrop {
    EditorCommandScope scope;
    std::vector<sentwin::scene::GameObjectReparentRequest> requests;
    bool changed=false;
};
template<class Location>
std::optional<HierarchyBatchDrop> hierarchy_batch_drop(const HierarchyObjectDrag& drag,
    const GameObjectId& target,HierarchyReparentDropZone zone,std::size_t child_count,
    std::size_t root_count,Location location) {
    using Zone=HierarchyReparentDropZone;
    const auto target_location=location(target);
    if(zone!=Zone::RootEnd && (!target.valid() || !target_location))return {};
    GameObjectId parent;
    std::size_t slot=root_count;
    if(zone==Zone::Onto){parent=target;slot=child_count;}
    else if(zone!=Zone::RootEnd){parent=target_location->parent_id;slot=target_location->sibling_index+(zone==Zone::Below?1:0);}
    std::size_t removed_before=0;
    for(const auto& id:drag.roots) {
        if(id==target)return {};
        const auto source=location(id);if(!source)return {};
        if(source->parent_id==parent && source->sibling_index<slot)++removed_before;
    }
    slot-=std::min(slot,removed_before);
    HierarchyBatchDrop result{drag.scope,{},false};
    for(const auto& id:drag.roots) {
        const auto before=location(id);const auto index=slot+result.requests.size();
        result.changed|=before->parent_id!=parent || before->sibling_index!=index;
        result.requests.push_back({id,parent,index,true});
    }
    return result;
}
struct HierarchyDragAssist {
    GameObjectId hover;
    double since=0,last_scroll=0;
    void reset(){*this={};}
    bool expand(const GameObjectId& id,bool collapsed,bool valid,double now) {
        if(!valid||!collapsed||!id.valid()){hover={};return false;}
        if(hover!=id){hover=id;since=now;return false;}
        if(now-since<0.65)return false;
        hover={};return true;
    }
    float scroll(float mouse,float top,float bottom,float dpi,double now) {
        if(now-last_scroll<0.05)return 0;
        const float elapsed=static_cast<float>(std::min(0.1,now-last_scroll));last_scroll=now;
        const float edge=24*dpi;
        if(mouse<top||mouse>bottom)return 0;
        if(mouse<top+edge)return -400*dpi*elapsed;
        if(mouse>bottom-edge)return 400*dpi*elapsed;
        return 0;
    }
};
}
