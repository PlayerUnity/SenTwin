#pragma once
#include "../scene/GameObjectId.h"
#include <algorithm>
#include <cstdint>
#include <span>
#include <string>
#include "EditorSceneSession.h"
#include "UIEditorInteraction.h"
#include "UIEditorOverlapMenu.h"
#include "../runtime/ui/UIRectLayout.h"
#include <map>
#include <limits>

namespace sentwin::editor {
struct UIEditorCanvasFrame { GameObjectId id; runtime::ui::UiVec2 size; std::int32_t sort_order = 0; };
class UIEditorCanvasWorkspace {
public:
    using Vec = runtime::ui::UiVec2;
    bool reconcile(const std::string& project, const std::string& scene, std::uint64_t generation,
        std::span<const UIEditorCanvasFrame> frames) {
        const bool changed = project != project_ || scene != scene_ || generation != generation_;
        if (changed) { positions_.clear(); project_ = project; scene_ = scene; generation_ = generation; }
        if (!changed && frames.size() == frames_.size() && std::equal(frames.begin(), frames.end(), frames_.begin(),
            [](const auto& a, const auto& b) { return a.id == b.id && a.size == b.size && a.sort_order == b.sort_order; })) return false;
        frames_.assign(frames.begin(), frames.end());
        std::sort(frames_.begin(), frames_.end(), [](const auto& a, const auto& b) {
            return a.sort_order == b.sort_order ? a.id < b.id : a.sort_order < b.sort_order; });
        for (auto it = positions_.begin(); it != positions_.end();) {
            if (std::none_of(frames_.begin(), frames_.end(), [&](const auto& f) { return f.id == it->first; })) it = positions_.erase(it);
            else ++it;
        }
        float right = 0;
        for (const auto& f : frames_) if (positions_.contains(f.id)) right = std::max(right, positions_[f.id].x + f.size.x + 80);
        for (const auto& f : frames_) if (!positions_.contains(f.id)) { positions_[f.id] = {right,32}; right += f.size.x + 80; }
        return changed;
    }
    Vec position(const GameObjectId& id) const { const auto it = positions_.find(id); return it == positions_.end() ? Vec{} : it->second; }
    bool move(const GameObjectId& id, Vec p) {
        if (!positions_.contains(id) || !std::isfinite(p.x) || !std::isfinite(p.y) || std::abs(p.x)>10000000 || std::abs(p.y)>10000000) return false;
        positions_[id] = p; return true;
    }
    runtime::ui::UiCalculatedRect bounds(const GameObjectId& id = {}) const {
        Vec min{std::numeric_limits<float>::max(),std::numeric_limits<float>::max()}, max{-min.x,-min.y};
        bool any = false;
        for (const auto& f : frames_) if (!id.valid() || f.id == id) {
            const auto p = position(f.id); any = true;
            min.x = std::min(min.x,p.x); min.y = std::min(min.y,p.y-32);
            max.x = std::max(max.x,p.x+f.size.x); max.y = std::max(max.y,p.y+f.size.y);
        }
        return any ? runtime::ui::UiCalculatedRect{min,{max.x-min.x,max.y-min.y}} : runtime::ui::UiCalculatedRect{};
    }
    GameObjectId hit(Vec p, float header_units = 32) const {
        for (auto it = frames_.rbegin(); it != frames_.rend(); ++it) {
            auto pos = position(it->id);
            if (p.x>=pos.x && p.x<pos.x+it->size.x && p.y>=pos.y-header_units && p.y<pos.y+it->size.y) return it->id;
        }
        return {};
    }
    static bool visible(runtime::ui::UiCalculatedRect a, runtime::ui::UiCalculatedRect b) {
        return a.min.x+a.size.x>b.min.x && b.min.x+b.size.x>a.min.x && a.min.y+a.size.y>b.min.y && b.min.y+b.size.y>a.min.y;
    }
    std::vector<EditorSessionState::CanvasPlacement> capture() const {
        std::vector<EditorSessionState::CanvasPlacement> out;
        for (const auto& [id,p] : positions_) out.push_back({id.value(),p.x,p.y});
        return out;
    }
    void restore(std::span<const EditorSessionState::CanvasPlacement> saved) {
        for (const auto& p : saved) move(GameObjectId::from_string(p.object_id), {p.x,p.y});
    }
private:
    std::string project_, scene_;
    std::uint64_t generation_ = 0;
    std::map<GameObjectId,Vec> positions_;
    std::vector<UIEditorCanvasFrame> frames_;
};
// Editor-only view state. No Scene/Component pointers or copied UI object tree.
class UIEditorPanelState {
public:
    bool open() const noexcept { return open_; }
    void set_open(bool value) { open_ = value; if (!value) clear_scene(); }
    const GameObjectId& canvas_id() const noexcept { return canvas_id_; }
    void clear_scene() { canvas_id_ = {}; followed_selection_ = {}; project_.clear(); scene_.clear(); generation_ = 0; interaction_.reset(); overlap_menu_.cancel(); }
    UIEditorInteraction& interaction() noexcept { return interaction_; }
    UIEditorOverlapMenu& overlap_menu() noexcept { return overlap_menu_; }
    void reconcile(const std::string& project, const std::string& scene,
        std::uint64_t generation, std::span<const GameObjectId> canvases,
        const GameObjectId& preferred = {}) {
        if (project != project_ || scene != scene_ || generation != generation_) {
            clear_scene(); project_ = project; scene_ = scene; generation_ = generation;
        }
        if (!open_ || project.empty() || scene.empty() || generation == 0) {
            canvas_id_ = {}; return;
        }
        const auto contains = [&](const GameObjectId& id) {
            return id.valid() && std::find(canvases.begin(), canvases.end(), id) != canvases.end();
        };
        if (!contains(canvas_id_))
            canvas_id_ = contains(preferred) ? preferred :
                canvases.empty() ? GameObjectId{} : canvases.front();
    }
    void follow_selection(const GameObjectId& object, const GameObjectId& canvas,
        std::span<const GameObjectId> canvases) {
        if (object == followed_selection_) return;
        followed_selection_ = object;
        select_canvas(canvas, canvases);
    }
    bool select_canvas(const GameObjectId& id, std::span<const GameObjectId> canvases) {
        if (!open_ || project_.empty() || scene_.empty() || generation_ == 0 ||
            !id.valid() || std::find(canvases.begin(), canvases.end(), id) == canvases.end()) return false;
        canvas_id_ = id; return true;
    }
private:
    bool open_ = false;
    UIEditorInteraction interaction_;
    UIEditorOverlapMenu overlap_menu_;
    GameObjectId canvas_id_;
    GameObjectId followed_selection_;
    std::string project_, scene_;
    std::uint64_t generation_ = 0;
};
} // namespace sentwin::editor
