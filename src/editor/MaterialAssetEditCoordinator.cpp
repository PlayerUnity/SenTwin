#include "MaterialAssetEditCoordinator.h"
#include "../assets/MaterialAssetSerializer.h"
#include <algorithm>
namespace sentwin::editor {
namespace {
MaterialAsset author_content(const MaterialAsset& value) {
    MaterialAsset result;
    result.material.base_color=value.material.base_color;
    result.material.metallic=value.material.metallic;
    result.material.roughness=value.material.roughness;
    result.opacity=value.opacity;result.alpha_mode=value.alpha_mode;result.alpha_cutoff=value.alpha_cutoff;
    result.double_sided=value.double_sided;result.use_vertex_colors=value.use_vertex_colors;
    result.textures=value.textures;
    result.emissive_color=value.emissive_color;result.emissive_intensity=value.emissive_intensity;
    result.normal_scale=value.normal_scale;result.occlusion_strength=value.occlusion_strength;
    return result;
}
size_t content_storage(const MaterialAsset& content) {
    size_t bytes=content.textures.capacity()*sizeof(assets::MaterialTextureBinding);
    for(const auto& binding:content.textures)bytes+=binding.texture_ref.uuid.capacity()+1;
    return bytes;
}
bool pending(const MaterialAssetEditCoordinator::Entry& entry) {
    return entry.before_pending||!entry.error.empty()||!MaterialAssetSerializer::same_content(entry.value,entry.before);
}
}
void MaterialAssetEditCoordinator::clear() {
    entries_.clear();active_.clear();history_.clear();history_bytes_=0;++revision_;
}
void MaterialAssetEditCoordinator::forget_history(const std::string& id) {
    if(const auto i=history_.find(id);i!=history_.end()) {
        history_bytes_-=i->second.bytes;history_.erase(i);++revision_;
    }
}
MaterialAssetEditCoordinator::HistoryState MaterialAssetEditCoordinator::history(const std::string& id) const {
    const auto i=history_.find(id);
    const auto* draft=find(id);
    if(!active_.empty() || (draft && (draft->rename || draft->source_conflict)) || i==history_.end())return {revision_};
    return {revision_,i->second.cursor!=0,i->second.cursor<i->second.steps.size()};
}
const std::string* MaterialAssetEditCoordinator::source_version(const std::string& id) const {
    const auto i=history_.find(id);
    return i!=history_.end()&&!i->second.source.empty()?&i->second.source:nullptr;
}
size_t MaterialAssetEditCoordinator::source_version_limit(const std::string& id) const {
    const auto i=history_.find(id);
    size_t retained=i==history_.end()?sizeof(Track)+sizeof(std::string)+id.size()+2:i->second.bytes-i->second.source.size();
    size_t count=1;
    for(const auto& [key,track]:history_)if(key!=id && entries_.contains(key)){retained+=track.bytes;++count;}
    return retained<max_history_bytes&&count<=max_tracks?max_history_bytes-retained:0;
}
bool MaterialAssetEditCoordinator::evict_clean(const std::string& except) {
    auto oldest=history_.end();
    for(auto i=history_.begin();i!=history_.end();++i)
        if(i->first!=except&&!entries_.contains(i->first)&&(oldest==history_.end()||i->second.touched<oldest->second.touched))oldest=i;
    if(oldest==history_.end())return false;
    forget_history(oldest->first);return true;
}
bool MaterialAssetEditCoordinator::remember_source(const std::string& id,std::string_view bytes) {
    if(bytes.empty()||bytes.size()>source_version_limit(id))return false;
    if(!history_.contains(id)) {
        while(history_.size()>=max_tracks)if(!evict_clean(id))return false;
        history_[id].bytes=sizeof(Track)+sizeof(std::string)+id.size()+2;
        history_bytes_+=history_.at(id).bytes;
    }
    auto& track=history_.at(id);
    while(history_bytes_-track.source.size()+bytes.size()>max_history_bytes)if(!evict_clean(id))return false;
    auto replacement=std::string(bytes);
    track.bytes=track.bytes-track.source.size()+replacement.size();
    history_bytes_=history_bytes_-track.source.size()+replacement.size();
    track.source.swap(replacement);track.touched=++revision_;
    return true;
}
void MaterialAssetEditCoordinator::source_conflict(const std::string& id,std::string diagnostic) {
    if(auto i=entries_.find(id);i!=entries_.end()) {
        i->second.source_conflict=true;i->second.error=std::move(diagnostic);
        i->second.revision=++revision_;
    } else forget_history(id);
}
void MaterialAssetEditCoordinator::note_saved_value(const MaterialAsset& value) {
    if(auto i=entries_.find(value.handle.uuid);i!=entries_.end())i->second.committed=value;
}
bool MaterialAssetEditCoordinator::reload_source(const std::string& id,std::string_view version) {
    const auto* draft=find(id);
    if(!active_.empty()||!draft||!draft->source_conflict||version.empty()||version.size()>source_version_limit(id))return false;
    // Only discard this UUID, after the caller has verified the replacement.
    forget_history(id);entries_.erase(id);
    return remember_source(id,version);
}
bool MaterialAssetEditCoordinator::fit_history(const std::string& id,size_t bytes) const {
    const auto* source=source_version(id);
    const size_t overhead=sizeof(Track)+sizeof(std::string)+id.size()+2+(source?source->size():0);
    if(overhead>max_history_bytes || bytes>max_history_bytes-overhead)return false;
    if(const auto exists=history_.contains(id);(exists||history_.size()<max_tracks)&&
        bytes+(exists?0:overhead)<=max_history_bytes-history_bytes_)return true;
    size_t required=bytes+overhead,required_tracks=1;
    for(const auto& [key,track]:history_)if(key!=id && entries_.contains(key)) {
        required+=track.bytes;++required_tracks;
    }
    return required<=max_history_bytes && required_tracks<=max_tracks;
}
void MaterialAssetEditCoordinator::append_history(const std::string& id,Step step) {
    const size_t overhead=sizeof(Track)+sizeof(std::string)+id.size()+2;
    if(!history_.contains(id)) {
        while(history_.size()>=max_tracks || history_bytes_+overhead+step.bytes>max_history_bytes) {
            if(!evict_clean(id))return; // preflight in apply guarantees space
        }
        history_[id].bytes=overhead;history_bytes_+=overhead;
    }
    auto& track=history_.at(id);
    const auto drop=[&](size_t bytes){track.bytes-=bytes;history_bytes_-=bytes;};
    while(track.steps.size()>track.cursor){drop(track.steps.back().bytes);track.steps.pop_back();}
    while(!track.steps.empty() && (track.steps.size()>=max_steps || history_bytes_+step.bytes>max_history_bytes)) {
        drop(track.steps.front().bytes);track.steps.pop_front();
    }
    while(history_bytes_+step.bytes>max_history_bytes) {
        if(!evict_clean(id))return;
    }
    track.steps.push_back(std::move(step));
    track.bytes+=track.steps.back().bytes;history_bytes_+=track.steps.back().bytes;
    track.cursor=track.steps.size();track.touched=++revision_;
}
bool MaterialAssetEditCoordinator::replay(const AssetInspectorMaterialEdit& edit,MaterialAsset& current,
    const Save& save,std::string& error) {
    const auto id=current.handle.uuid;
    const auto state=history(id);
    const bool undo=edit.history_action==MaterialHistoryAction::Undo;
    if(edit.history_revision!=state.revision || !(undo?state.undo:state.redo)) {
        error="Material history action has expired or is unavailable";return false;
    }
    auto& track=history_.at(id);
    const auto& step=track.steps[undo?track.cursor-1:track.cursor];
    MaterialAsset target=undo?step.before:step.after;
    target.handle=current.handle;target.name=current.name;target.source_version=current.source_version;
    target.material.texture_slot=current.material.texture_slot;
    if(!MaterialAssetSerializer::validate(target,&error))return false;
    auto [i,inserted]=entries_.try_emplace(id);
    auto& draft=i->second;
    if(inserted)draft.committed=current;
    draft.before=current;current=std::move(target);draft.value=current;
    if(undo)--track.cursor;else ++track.cursor;
    draft.revision=track.touched=++revision_;
    // Save always verifies the source, even when the cursor returns to the
    // persisted value. The save owner skips a redundant physical write.
    if(!save(false,error)){draft.error=error;return false;}
    entries_.erase(i);return true;
}
const MaterialAssetEditCoordinator::Entry* MaterialAssetEditCoordinator::find(const std::string& id) const {
    const auto i=entries_.find(id);return i==entries_.end()?nullptr:&i->second;
}
std::vector<MaterialAsset> MaterialAssetEditCoordinator::pending_values() const {
    std::vector<MaterialAsset> values;
    for(const auto& [id,e]:entries_)if(pending(e))values.push_back(e.value);
    return values;
}
bool MaterialAssetEditCoordinator::has_pending() const {
    return std::any_of(entries_.begin(),entries_.end(),[](const auto& row){return pending(row.second);});
}
std::vector<MaterialAsset> MaterialAssetEditCoordinator::discard_pending() {
    std::vector<MaterialAsset> values;
    for(const auto& [id,e]:entries_){values.push_back(e.committed);forget_history(id);}
    entries_.clear();active_.clear();return values;
}
std::optional<MaterialAsset> MaterialAssetEditCoordinator::cancel_active() {
    const auto i=entries_.find(active_);if(i==entries_.end()){active_.clear();return {};}
    auto& e=i->second;
    if(!e.active){active_.clear();return {};}
    auto before=e.before;
    e.value=before;e.rename=e.before_rename;e.error=e.before_error;e.active=false;e.revision=++revision_;
    if(!e.before_pending)entries_.erase(i);
    active_.clear();return before;
}
bool MaterialAssetEditCoordinator::apply(const AssetInspectorMaterialEdit& edit,MaterialAsset& current,
    const Save& save,std::string& error) {
    const auto id=current.handle.uuid;
    if(edit.value.handle.uuid!=id){error="Material edit identity mismatch";return false;}
    if(edit.history_action==MaterialHistoryAction::Undo||edit.history_action==MaterialHistoryAction::Redo)return replay(edit,current,save,error);
    if(edit.history_action!=MaterialHistoryAction::None){error="Material source must be verified before reload";return false;}
    if(!active_.empty() && active_!=id){error="Previous Material edit must be cancelled before switching assets";return false;}
    if(edit.cancel || edit.cancel_control) {
        const auto i=entries_.find(id);
        if(i!=entries_.end() && i->second.active && (!edit.cancel_control||edit.cancel_control==i->second.control))
            if(const auto before=cancel_active())current=*before;
        return true;
    }
    if(const auto* draft=find(id);draft&&draft->source_conflict){error=draft->error;return false;}
    if(edit.explicit_save) {
        const auto i=entries_.find(id);
        if(i==entries_.end())return true;
        auto& draft=i->second;
        if(draft.active){error="Finish or cancel the active Material edit before saving";return false;}
        // The button is an instruction to save now, never a snapshot to write.
        current=draft.value;
        if(!save(draft.rename,error)){draft.error=error;return false;}
        entries_.erase(i);return true;
    }
    if(edit.changed&&!MaterialAssetSerializer::validate(edit.value,&error))return false;
    if(edit.changed && !MaterialAssetSerializer::same_content(current,edit.value)) {
        const auto* draft=find(id);
        const auto control=edit.activated_control?edit.activated_control:edit.changed_control;
        const auto& before=draft&&draft->active&&draft->control==control?draft->before:current;
        if(!fit_history(id,sizeof(Step)+content_storage(before)+content_storage(edit.value))) {
            error="Material history budget is full; resolve pending edits before continuing";return false;
        }
    }
    const auto finish=[&]() {
        const auto i=entries_.find(id);if(i==entries_.end())return true;
        auto& e=i->second;if(!e.active)return true;
        e.active=false;active_.clear();
        if(MaterialAssetSerializer::same_content(e.before,current)) {
            if(!e.before_pending)entries_.erase(i);
            else {e.rename=e.before_rename;e.error=e.before_error;}
            return true;
        }
        Step step{author_content(e.before),author_content(current)};
        if(!MaterialAssetSerializer::same_content(step.before,step.after)) {
            step.bytes=sizeof(Step)+content_storage(step.before)+content_storage(step.after);
            append_history(id,std::move(step));
        }
        if(!save(e.rename,error)){e.error=error;return false;}
        entries_.erase(i);return true;
    };
    const auto begin=edit.activated_control?edit.activated_control:edit.changed_control;
    if(begin && edit.commit_control && edit.commit_control!=begin) {
        const auto i=entries_.find(id);
        if(i!=entries_.end() && i->second.active && i->second.control==edit.commit_control) {
            i->second.rename|=edit.finish_renaming;(void)finish();
            if(const auto* draft=find(id);draft&&draft->source_conflict)return false;
        }
    }
    if(begin) {
        auto i=entries_.find(id);
        if(i!=entries_.end() && i->second.active && i->second.control!=begin) {
            (void)finish();
            if(const auto* draft=find(id);draft&&draft->source_conflict)return false;
        }
        i=entries_.find(id);
        if(i==entries_.end() || !i->second.active) {
            const bool pending=i!=entries_.end();
            auto& e=entries_[id];e.before=current;e.value=current;e.before_pending=pending;
            if(!pending)e.committed=current;
            e.before_rename=e.rename;e.before_error=e.error;e.active=true;e.control=begin;active_=id;
        }
    }
    if(edit.changed && !MaterialAssetSerializer::same_content(current,edit.value)) {
        if(!entries_.contains(id)) {
            auto& e=entries_[id];e.before=current;e.value=current;e.committed=current;e.active=true;e.control=edit.changed_control;active_=id;
        }
        current=edit.value;auto& e=entries_.at(id);e.value=current;
        e.rename|=edit.finish_renaming && (!edit.commit_control || edit.commit_control==e.control);
        e.revision=++revision_;e.error.clear();
    }
    if(auto i=entries_.find(id);i!=entries_.end()) {
        i->second.rename|=edit.finish_renaming && (!edit.commit_control || edit.commit_control==i->second.control);
        if(edit.commit && (!edit.commit_control || edit.commit_control==i->second.control))return finish();
    }
    return true;
}
}
