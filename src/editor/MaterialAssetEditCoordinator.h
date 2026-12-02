#pragma once
#include "AssetInspectorActions.h"
#include <functional>
#include <deque>
#include <map>

namespace sentwin::editor {
// Extends the existing Project material drafts. No Scene command/history,
// ImGui state, file I/O or resource ownership in this coordinator.
class MaterialAssetEditCoordinator {
public:
    struct Entry {
        MaterialAsset value, before, committed;
        bool rename=false, before_rename=false, before_pending=false, active=false, source_conflict=false;
        uint32_t control=0;
        uint64_t revision=0;
        std::string error,before_error;
    };
    using Save = std::function<bool(bool rename,std::string& error)>; // synchronous borrow only
    struct HistoryState { uint64_t revision=0; bool undo=false,redo=false; };
    static constexpr size_t max_steps=32,max_tracks=128,max_history_bytes=8*1024*1024;
    bool apply(const AssetInspectorMaterialEdit&,MaterialAsset& current,const Save&,std::string& error);
    HistoryState history(const std::string& uuid) const;
    void forget_history(const std::string& uuid);
    const std::string* source_version(const std::string& uuid) const;
    size_t source_version_limit(const std::string& uuid) const;
    bool remember_source(const std::string& uuid,std::string_view version);
    void note_saved_value(const MaterialAsset&);
    bool reload_source(const std::string& uuid,std::string_view version);
    void source_conflict(const std::string& uuid,std::string diagnostic);
    std::optional<MaterialAsset> cancel_active();
    const Entry* find(const std::string& uuid) const;
    [[nodiscard]] bool has_pending() const;
    std::vector<MaterialAsset> pending_values() const;
    std::vector<MaterialAsset> discard_pending(); // explicit user action only
    void clear();
private:
    // Projected snapshots have empty identity/name/compatibility fields. No
    // file paths, loaded TextureRefs, Scene objects or preview results.
    struct Step { MaterialAsset before,after; size_t bytes=0; };
    struct Track { std::deque<Step> steps; std::string source; size_t cursor=0,bytes=0; uint64_t touched=0; };
    bool evict_clean(const std::string& except);
    bool fit_history(const std::string&,size_t) const;
    void append_history(const std::string&,Step);
    bool replay(const AssetInspectorMaterialEdit&,MaterialAsset&,const Save&,std::string&);
    std::map<std::string,Entry> entries_;
    std::map<std::string,Track> history_;
    size_t history_bytes_=0;
    std::string active_;
    uint64_t revision_=0;
};
}
