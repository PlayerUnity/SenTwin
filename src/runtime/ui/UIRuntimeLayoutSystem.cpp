#include "UIRuntimeLayoutSystem.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <unordered_set>

namespace sentwin::runtime::ui {
namespace {

std::uint64_t mix(std::uint64_t hash, std::uint64_t value) noexcept {
    return (hash ^ value) * 1099511628211ull;
}

std::uint64_t mix_vec(std::uint64_t hash, UiVec2 value) noexcept {
    hash = mix(hash, std::bit_cast<std::uint32_t>(value.x));
    return mix(hash, std::bit_cast<std::uint32_t>(value.y));
}

std::uint64_t source_fingerprint(const UiLayoutNodeSnapshot& node) {
    std::uint64_t hash = 14695981039346656037ull;
    hash = mix(hash, std::hash<std::string>{}(node.parent_id.value()));
    hash = mix(hash, node.active ? 1u : 0u);
    if (node.canvas) {
        const auto& value = *node.canvas;
        hash = mix(hash, 0xCAu);
        hash = mix(hash, value.enabled ? 1u : 0u);
        hash = mix(hash, static_cast<std::uint8_t>(value.render_mode));
        // Local layout depends on size/scaling, not the world placement,
        // input policy or painter's sorting layer. Keep inactive mode values
        // persistent without invalidating every descendant's text geometry.
        if(value.render_mode==UiCanvasRenderMode::WorldSpace)hash=mix_vec(hash,value.world_size);
        else {
            hash = mix_vec(hash, value.reference_resolution);
            hash = mix(hash, static_cast<std::uint8_t>(value.scale_mode));
            hash = mix(hash, std::bit_cast<std::uint32_t>(value.match_width_or_height));
        }
    }
    if (node.rect) {
        const auto& value = *node.rect;
        hash = mix(hash, 0xECu);
        hash = mix(hash, value.enabled ? 1u : 0u);
        hash = mix_vec(hash, value.anchor_min);
        hash = mix_vec(hash, value.anchor_max);
        hash = mix_vec(hash, value.pivot);
        hash = mix_vec(hash, value.anchored_position);
        hash = mix_vec(hash, value.size_delta);
        hash = mix_vec(hash, value.minimum_size);
        hash = mix(hash, std::bit_cast<std::uint32_t>(value.rotation_degrees));
    }
    return hash;
}

UiCalculatedRect to_screen(UiCalculatedRect logical, float scale) noexcept {
    return {{logical.min.x * scale, logical.min.y * scale},
            {logical.size.x * scale, logical.size.y * scale}};
}

UiCalculatedRect intersect(UiCalculatedRect a, UiCalculatedRect b) noexcept {
    const float min_x = std::max(a.min.x, b.min.x);
    const float min_y = std::max(a.min.y, b.min.y);
    const float max_x = std::min(a.min.x + a.size.x, b.min.x + b.size.x);
    const float max_y = std::min(a.min.y + a.size.y, b.min.y + b.size.y);
    return {{min_x, min_y}, {std::max(0.0f, max_x - min_x),
                            std::max(0.0f, max_y - min_y)}};
}

bool finite_rect(UiCalculatedRect rect) noexcept {
    return std::isfinite(rect.min.x) && std::isfinite(rect.min.y) &&
        std::isfinite(rect.size.x) && std::isfinite(rect.size.y);
}

} // namespace

void UIRuntimeLayoutSystem::invalidate() noexcept {
    if (!cache_.empty() || !entries_.empty() || valid_viewport_) ++generation_;
    cache_.clear();
    entries_.clear();
    project_uuid_.clear();
    scene_identity_.clear();
    scene_generation_ = 0;
    structure_fingerprint_ = 0;
    valid_viewport_ = false;
}

UiLayoutUpdateResult UIRuntimeLayoutSystem::update(
    const UiLayoutSceneSnapshot& scene, UiVec2 game_view_pixels,
    float dpi_scale, UiLayoutCollection collection) {
    UiLayoutUpdateResult result;
    result.statistics.input_nodes = scene.nodes.size();
    if (scene.project_uuid.empty() || scene.scene_identity.empty() ||
        scene.scene_generation == 0 || !std::isfinite(dpi_scale) ||
        dpi_scale <= 0.0f) {
        invalidate();
        result.layout_generation = generation_;
        return result;
    }

    const bool scope_changed = project_uuid_ != scene.project_uuid ||
        scene_identity_ != scene.scene_identity ||
        scene_generation_ != scene.scene_generation;
    result.statistics.scope_rebuilt = scope_changed;
    if (scope_changed) {
        cache_.clear();
        entries_.clear();
        structure_fingerprint_ = 0;
        project_uuid_ = scene.project_uuid;
        scene_identity_ = scene.scene_identity;
        scene_generation_ = scene.scene_generation;
        valid_viewport_ = false;
    }

    if (!valid_viewport(game_view_pixels) && collection == UiLayoutCollection::OverlayOutput) {
        if (valid_viewport_ || !entries_.empty() || !cache_.empty()) ++generation_;
        valid_viewport_ = false;
        entries_.clear();
        cache_.clear();
        result.status = UiLayoutUpdateStatus::ZeroViewport;
        result.layout_generation = generation_;
        return result;
    }
    const bool viewport_changed = !valid_viewport_ ||
        viewport_ != game_view_pixels || dpi_scale_ != dpi_scale;
    result.statistics.viewport_rebuilt = viewport_changed;
    if (viewport_changed) std::erase_if(cache_, [](const auto& item) {
        return item.second.entry.render_mode == UiCanvasRenderMode::ScreenSpaceOverlay;
    });
    viewport_ = game_view_pixels;
    dpi_scale_ = dpi_scale;
    valid_viewport_ = true;

    const std::size_t count = scene.nodes.size();
    std::unordered_map<GameObjectId, std::size_t> index;
    index.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!scene.nodes[i].id.valid() ||
            !index.emplace(scene.nodes[i].id, i).second) {
            invalidate();
            result.layout_generation = generation_;
            return result;
        }
    }
    std::vector<std::vector<std::size_t>> children(count);
    std::vector<std::size_t> roots;
    roots.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto& parent = scene.nodes[i].parent_id;
        if (!parent.valid()) {
            roots.push_back(i);
            continue;
        }
        const auto found = index.find(parent);
        if (found == index.end() || found->second == i) {
            invalidate();
            result.layout_generation = generation_;
            return result;
        }
        children[found->second].push_back(i);
    }
    const auto sibling_less = [&](std::size_t left, std::size_t right) {
        const auto& a = scene.nodes[left];
        const auto& b = scene.nodes[right];
        return a.sibling_index == b.sibling_index
            ? a.id < b.id : a.sibling_index < b.sibling_index;
    };
    std::sort(roots.begin(), roots.end(), sibling_less);
    for (auto& siblings : children)
        std::sort(siblings.begin(), siblings.end(), sibling_less);

    std::vector<bool> effective_active(count, false);
    std::vector<std::size_t> ordered;
    ordered.reserve(count);
    for (const auto root : roots) {
        effective_active[root] = scene.nodes[root].active;
        ordered.push_back(root);
    }
    for (std::size_t cursor = 0; cursor < ordered.size(); ++cursor) {
        const auto parent = ordered[cursor];
        for (const auto child : children[parent]) {
            effective_active[child] = effective_active[parent] && scene.nodes[child].active;
            ordered.push_back(child);
        }
    }
    if (ordered.size() != count) { // A cycle has no root, or is detached from all roots.
        invalidate();
        result.layout_generation = generation_;
        return result;
    }

    std::vector<std::size_t> sorted_ids(count);
    std::iota(sorted_ids.begin(), sorted_ids.end(), 0);
    std::sort(sorted_ids.begin(), sorted_ids.end(), [&](auto a, auto b) {
        return scene.nodes[a].id < scene.nodes[b].id;
    });
    std::uint64_t structure = 14695981039346656037ull;
    for (const auto i : sorted_ids) {
        const auto& node = scene.nodes[i];
        structure = mix(structure, std::hash<std::string>{}(node.id.value()));
        structure = mix(structure, std::hash<std::string>{}(node.parent_id.value()));
        structure = mix(structure, node.sibling_index);
    }
    result.statistics.hierarchy_changed = structure != structure_fingerprint_;
    structure_fingerprint_ = structure;

    std::vector<std::size_t> canvases;
    for (std::size_t i = 0; i < count; ++i)
        if (scene.nodes[i].canvas) canvases.push_back(i);
    std::sort(canvases.begin(), canvases.end(), [&](auto a, auto b) {
        const auto& left = scene.nodes[a];
        const auto& right = scene.nodes[b];
        return left.canvas->sort_order == right.canvas->sort_order
            ? left.id < right.id
            : left.canvas->sort_order < right.canvas->sort_order;
    });
    result.statistics.canvas_count = canvases.size();
    std::vector<UiLayoutEntry> next_entries;
    next_entries.reserve(cache_.size() + canvases.size());
    const UiCalculatedRect viewport{{0.0f, 0.0f}, game_view_pixels};
    std::uint64_t paint_order = 0;
    struct Pending {
        std::size_t index;
        UiCalculatedRect parent_logical;
        UiCalculatedRect parent_clip;
        float scale;
        std::uint64_t parent_generation;
        UiTransform2D transform{};
        std::vector<UiVec2> clip_polygon;
    };
    std::vector<Pending> pending;
    for (const auto canvas_index : canvases) {
        const auto& canvas_node = scene.nodes[canvas_index];
        const bool world = canvas_node.canvas->render_mode == UiCanvasRenderMode::WorldSpace;
        if (world && collection == UiLayoutCollection::OverlayOutput) continue;
        if (!world && collection == UiLayoutCollection::WorldOnly) continue;
        bool unsupported_nesting = false;
        auto parent = canvas_node.parent_id;
        while (parent.valid()) {
            const auto ancestor = index.find(parent);
            if (ancestor == index.end()) break;
            const auto& node = scene.nodes[ancestor->second];
            if (node.canvas && (world || node.canvas->render_mode == UiCanvasRenderMode::WorldSpace)) {
                unsupported_nesting = true; break;
            }
            parent = node.parent_id;
        }
        // A World root containing any nested Canvas is unsupported as a whole.
        if (world) for (const auto other : canvases) {
            auto ancestor = scene.nodes[other].parent_id;
            for (std::size_t depth = 0; ancestor.valid() && depth < count; ++depth) {
                if (ancestor == canvas_node.id) { unsupported_nesting = true; break; }
                const auto found = index.find(ancestor);
                if (found == index.end()) break;
                ancestor = scene.nodes[found->second].parent_id;
            }
        }
        if (unsupported_nesting) {
            result.diagnostics.push_back({canvas_node.id, UiLayoutDiagnosticCode::UnsupportedCanvasNesting});
            ++result.statistics.invalid_subtrees; continue;
        }
        if (!effective_active[canvas_index] || !canvas_node.canvas->enabled)
            continue;
        const auto canvas_result = canvas_layout(*canvas_node.canvas, game_view_pixels);
        if (!canvas_result.valid()) {
            if (canvas_result.status == UiRectLayoutStatus::InvalidData)
                result.diagnostics.push_back({canvas_node.id, UiLayoutDiagnosticCode::InvalidCanvasData});
            ++result.statistics.invalid_subtrees;
            continue;
        }
        const auto root_clip = world ? canvas_result.logical_rect : viewport;
        pending.push_back({canvas_index, canvas_result.logical_rect,
            root_clip, canvas_result.canvas_scale, 0});
        const auto viewport_corners=ui_corners(root_clip);
        pending.back().clip_polygon.assign(viewport_corners.begin(),viewport_corners.end());
        while (!pending.empty()) {
            const Pending current = pending.back();
            pending.pop_back();
            const auto& node = scene.nodes[current.index];
            if (!effective_active[current.index]) continue;
            if (current.index != canvas_index && node.canvas) continue;

            UiCalculatedRect logical = current.parent_logical;
            UiCalculatedRect clip = current.parent_clip;
            std::uint64_t dependency_generation = current.parent_generation;
            auto transform=current.transform;
            auto clip_polygon=current.clip_polygon;
            if (node.rect || current.index == canvas_index) {
                const auto fingerprint = source_fingerprint(node);
                auto found = cache_.find(node.id);
                const bool dirty = found == cache_.end() ||
                    found->second.source_fingerprint != fingerprint ||
                    found->second.parent_layout_generation != current.parent_generation;
                if (dirty) {
                    if (node.rect) {
                        const auto calculated = calculate_rect_layout(
                            *node.rect, current.parent_logical, current.scale);
                        if (!calculated.valid()) {
                            if (calculated.status == UiRectLayoutStatus::InvalidData)
                                ++result.statistics.invalid_subtrees;
                            continue;
                        }
                        logical = calculated.logical_rect;
                    }
                    const auto screen = to_screen(logical, current.scale);
                    if (node.rect) transform=ui_compose(current.transform,ui_rotation(node.rect->rotation_degrees,
                        {screen.min.x+screen.size.x*node.rect->pivot.x,screen.min.y+screen.size.y*node.rect->pivot.y}));
                    const auto corners=ui_corners(screen,transform);
                    clip_polygon=ui_clip_polygon(corners,current.clip_polygon);
                    clip = ui_polygon_bounds(clip_polygon);
                    if (!finite_rect(screen) || !finite_rect(clip)) {
                        ++result.statistics.invalid_subtrees;
                        continue;
                    }
                    CachedNode cached;
                    cached.source_fingerprint = fingerprint;
                    cached.parent_layout_generation = current.parent_generation;
                    cached.entry = {node.id, canvas_node.id, screen, clip,
                        canvas_node.canvas->sort_order, 0, ++node_generation_};
                    cached.entry.transform=transform;
                    cached.entry.clip_polygon=clip_polygon;
                    cached.entry.render_mode=canvas_node.canvas->render_mode;
                    cached.entry.canvas_scale=current.scale;
                    found = cache_.insert_or_assign(node.id, std::move(cached)).first;
                    ++result.statistics.recalculated_nodes;
                } else {
                    const auto& screen = found->second.entry.screen_rect;
                    logical = {{screen.min.x / current.scale,
                                screen.min.y / current.scale},
                               {screen.size.x / current.scale,
                                screen.size.y / current.scale}};
                    clip = found->second.entry.clip_rect;
                    transform=found->second.entry.transform;
                    clip_polygon=found->second.entry.clip_polygon;
                    ++result.statistics.reused_nodes;
                }
                dependency_generation = found->second.entry.layout_generation;
                auto entry = found->second.entry;
                entry.canvas_sort_order = canvas_node.canvas->sort_order;
                entry.render_mode = canvas_node.canvas->render_mode;
                entry.paint_order = paint_order++;
                next_entries.push_back(std::move(entry));
            }
            const auto& descendants = children[current.index];
            for (auto it = descendants.rbegin(); it != descendants.rend(); ++it)
                pending.push_back({*it, logical, clip, current.scale,
                    dependency_generation,transform,clip_polygon});
        }
    }
    // Do not retain a previous visible layout for disabled, detached, or
    // invalid nodes. Re-enabling them must create a fresh node generation.
    std::unordered_set<GameObjectId> live_ids;
    live_ids.reserve(next_entries.size());
    for (const auto& entry : next_entries)
        live_ids.insert(entry.game_object_id);
    for (auto it = cache_.begin(); it != cache_.end();) {
        if (!live_ids.contains(it->first)) it = cache_.erase(it);
        else ++it;
    }
    const bool ordering_changed=!std::equal(next_entries.begin(),next_entries.end(),entries_.begin(),entries_.end(),
        [](const auto& a,const auto& b){return a.game_object_id==b.game_object_id&&a.canvas_id==b.canvas_id&&
            a.canvas_sort_order==b.canvas_sort_order&&a.paint_order==b.paint_order;});
    if (scope_changed || viewport_changed || result.statistics.hierarchy_changed || ordering_changed ||
        result.statistics.recalculated_nodes != 0 ||
        next_entries.size() != entries_.size()) ++generation_;
    entries_ = std::move(next_entries);
    result.status = UiLayoutUpdateStatus::Ready;
    result.statistics.output_count = entries_.size();
    result.layout_generation = generation_;
    return result;
}

} // namespace sentwin::runtime::ui
