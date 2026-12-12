#include "GameObjectContainer.h"
#include "../core/FrameDiagnostics.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace {

struct NumberedName {
    std::string base;
    uint64_t next_suffix = 1;
};

NumberedName split_numbered_name(std::string_view name) {
    NumberedName result{std::string(name), 1};
    if (name.size() < 4 || name.back() != ')') return result;
    const size_t open = name.rfind('(');
    if (open == std::string_view::npos || open == 0) return result;
    uint64_t number = 0;
    const char* first = name.data() + open + 1;
    const char* last = name.data() + name.size() - 1;
    const auto parsed = std::from_chars(first, last, number);
    if (parsed.ec != std::errc{} || parsed.ptr != last ||
        number == std::numeric_limits<uint64_t>::max()) return result;
    size_t base_end = open;
    if (name[base_end - 1] == ' ') --base_end;
    if (base_end == 0) return result;
    result.base = std::string(name.substr(0, base_end));
    result.next_suffix = number + 1;
    return result;
}

} // namespace

GameObject& GameObjectContainer::create(
    std::string name,
    GameObjectId id,
    size_t insertion_index) {
    if (!id.valid() || find(id) != nullptr)
        id = GameObjectId::generate();
    auto object = std::make_unique<GameObject>(
        unique_name(name.empty() ? "GameObject" : name),
        std::move(id));
    GameObject& result = *object;
    if (insertion_index >= objects_.size())
        objects_.push_back(std::move(object));
    else
        objects_.insert(
            objects_.begin() + static_cast<std::ptrdiff_t>(insertion_index),
            std::move(object));
    hierarchy_.register_object(result);
    return result;
}

GameObject* GameObjectContainer::restore(std::string name, GameObjectId id, size_t root_sibling_index) {
    if (!id.valid() || find(id)) return nullptr;
    auto object = std::make_unique<GameObject>(std::move(name), std::move(id));
    auto* restored = object.get();
    auto insertion = objects_.end();
    if (root_sibling_index < objects_.size()) {
        size_t root_index = 0;
        insertion = std::find_if(objects_.begin(), objects_.end(), [&](const auto& existing) {
            return !existing->parent_id().valid() && root_index++ == root_sibling_index;
        });
    }
    const auto position = objects_.insert(insertion, std::move(object));
    try {
        if (hierarchy_.register_object(*restored)) return restored;
    } catch (...) {
        objects_.erase(position);
        throw;
    }
    objects_.erase(position);
    return nullptr;
}

bool GameObjectContainer::attach_restored_child(const GameObjectId& child_id,
    const GameObjectId& parent_id, size_t sibling_index) {
    auto* child = find(child_id);
    auto* parent = find(parent_id);
    if (!child || !parent || child->parent_id().valid() ||
        hierarchy_.would_create_cycle(child_id, parent_id)) return false;
    auto restored_parent = parent_id;
    if (!parent->insert_child_id(child_id, sibling_index)) return false;
    child->set_parent_id(std::move(restored_parent));
    return true;
}

size_t GameObjectContainer::index_of(const GameObjectId& id) const {
    const auto found = std::find_if(
        objects_.begin(), objects_.end(),
        [&id](const std::unique_ptr<GameObject>& object) {
            return object && object->id() == id;
        });
    return found == objects_.end()
        ? static_cast<size_t>(-1)
        : static_cast<size_t>(std::distance(objects_.begin(), found));
}

GameObject* GameObjectContainer::find(const GameObjectId& id) {
    return hierarchy_.find(id);
}

const GameObject* GameObjectContainer::find(const GameObjectId& id) const {
    return hierarchy_.find(id);
}

GameObject* GameObjectContainer::duplicate(const GameObjectId& id) {
    const GameObject* source = find(id);
    if (source == nullptr) return nullptr;

    std::unique_ptr<GameObject> duplicate = source->clone(
        GameObjectId::generate(),
        make_unique_duplicate_name(source->name()));
    GameObject* result = duplicate.get();
    objects_.push_back(std::move(duplicate));
    hierarchy_.register_object(*result);
    if (source->parent_id().valid()) {
        hierarchy_.reparent(
            result->id(),
            source->parent_id(),
            false);
    }
    return result;
}

std::string GameObjectContainer::make_unique_duplicate_name(
    const std::string& source_name) const {
    const NumberedName numbered = split_numbered_name(
        source_name.empty() ? "GameObject" : source_name);
    for (uint64_t suffix = numbered.next_suffix;; ++suffix) {
        const std::string candidate =
            numbered.base + " (" + std::to_string(suffix) + ")";
        if (std::none_of(
                objects_.begin(), objects_.end(),
                [&candidate](const std::unique_ptr<GameObject>& object) {
                    return object && object->name() == candidate;
                }))
            return candidate;
    }
}

std::string GameObjectContainer::make_unique_game_object_name(
    const std::string& requested_name) const {
    return unique_name(requested_name.empty() ? "GameObject" : requested_name);
}

bool GameObjectContainer::remove(const GameObjectId& id) {
    if (find(id) == nullptr) return false;
    std::vector<GameObjectId> subtree;
    collect_subtree(id, subtree);
    for (auto iterator = subtree.rbegin(); iterator != subtree.rend();
         ++iterator) {
        hierarchy_.unregister_object(*iterator);
        std::erase_if(
            objects_,
            [&iterator](const std::unique_ptr<GameObject>& object) {
                return object->id() == *iterator;
            });
    }
    return true;
}

bool GameObjectContainer::set_parent(
    const GameObjectId& child_id,
    const GameObjectId& parent_id,
    bool keep_world_transform) {
    return hierarchy_.reparent(
        child_id,
        parent_id,
        keep_world_transform);
}

bool GameObjectContainer::set_parent_at(
    const GameObjectId& child_id,
    const GameObjectId& parent_id,
    size_t sibling_index) {
    return apply_reparent({child_id, parent_id, sibling_index, false});
}

std::optional<sentwin::scene::GameObjectHierarchyLocation>
GameObjectContainer::location_of(const GameObjectId& id) const {
    const GameObject* object = find(id);
    if (object == nullptr) return std::nullopt;
    if (const GameObject* parent = find(object->parent_id())) {
        const auto found = std::find(
            parent->children().begin(), parent->children().end(), id);
        if (found == parent->children().end()) return std::nullopt;
        return sentwin::scene::GameObjectHierarchyLocation{
            parent->id(), static_cast<size_t>(
                std::distance(parent->children().begin(), found))};
    }
    const std::vector<GameObjectId> roots = root_ids();
    const auto found = std::find(roots.begin(), roots.end(), id);
    if (found == roots.end()) return std::nullopt;
    return sentwin::scene::GameObjectHierarchyLocation{
        {}, static_cast<size_t>(std::distance(roots.begin(), found))};
}

std::optional<sentwin::scene::GameObjectReparentPlan>
GameObjectContainer::plan_reparent(
    const sentwin::scene::GameObjectReparentRequest& request) const {
    const auto source = location_of(request.object_id);
    if (!source || !request.object_id.valid() ||
        (request.target_parent_id.valid() &&
         find(request.target_parent_id) == nullptr) ||
        hierarchy_.would_create_cycle(
            request.object_id, request.target_parent_id)) {
        return std::nullopt;
    }

    size_t target_count = request.target_parent_id.valid()
        ? find(request.target_parent_id)->children().size()
        : root_ids().size();
    if (source->parent_id == request.target_parent_id && target_count > 0)
        --target_count; // The final list is indexed after removing the object.
    const size_t final_index = std::min(
        request.target_sibling_index, target_count);

    sentwin::scene::GameObjectReparentKind kind;
    if (source->parent_id == request.target_parent_id &&
        source->sibling_index == final_index) {
        kind = sentwin::scene::GameObjectReparentKind::NoChange;
    } else if (source->parent_id == request.target_parent_id) {
        kind = sentwin::scene::GameObjectReparentKind::ReorderWithinParent;
    } else if (!request.target_parent_id.valid()) {
        kind = sentwin::scene::GameObjectReparentKind::MoveToRoot;
    } else {
        kind = sentwin::scene::GameObjectReparentKind::CrossParent;
    }
    auto normalized = request;
    normalized.target_sibling_index = final_index;
    return sentwin::scene::GameObjectReparentPlan{
        normalized, *source,
        {request.target_parent_id, final_index}, kind};
}

std::optional<sentwin::scene::GameObjectReparentPlan>
GameObjectContainer::can_reparent(
    const sentwin::scene::GameObjectReparentRequest& request) {
    auto plan = plan_reparent(request);
    if (!plan || !hierarchy_.can_reparent(
            request.object_id, request.target_parent_id,
            request.keep_world_transform)) {
        return std::nullopt;
    }
    return plan;
}

bool GameObjectContainer::apply_reparent(
    const sentwin::scene::GameObjectReparentRequest& request,
    sentwin::scene::GameObjectReparentPlan* applied_plan) {
    const auto plan = can_reparent(request);
    if (!plan) return false;
    if (plan->kind == sentwin::scene::GameObjectReparentKind::NoChange) {
        if (applied_plan) *applied_plan = *plan;
        return true;
    }

    if (plan->source.parent_id == plan->target.parent_id) {
        if (plan->target.parent_id.valid()) {
            GameObject* parent = find(plan->target.parent_id);
            if (parent == nullptr ||
                !parent->remove_child_id(request.object_id) ||
                !parent->insert_child_id(
                    request.object_id, plan->target.sibling_index)) {
                return false;
            }
        } else if (!reorder_root(
                       request.object_id, plan->target.sibling_index)) {
            return false;
        }
    } else {
        if (!hierarchy_.reparent(
                request.object_id, request.target_parent_id,
                request.keep_world_transform)) {
            return false;
        }
        if (plan->target.parent_id.valid()) {
            GameObject* parent = find(plan->target.parent_id);
            if (parent == nullptr ||
                !parent->remove_child_id(request.object_id) ||
                !parent->insert_child_id(
                    request.object_id, plan->target.sibling_index)) {
                return false;
            }
        } else if (!reorder_root(
                       request.object_id, plan->target.sibling_index)) {
            return false;
        }
    }
    update_world_transforms();
    if (applied_plan) *applied_plan = *plan;
    return true;
}

bool GameObjectContainer::active_in_hierarchy(
    const GameObjectId& id) const {
    const GameObject* object = find(id);
    std::unordered_set<GameObjectId> visited;
    while (object != nullptr) {
        if (!visited.insert(object->id()).second) return false;
        if (!object->active()) return false;
        if (!object->parent_id().valid()) return true;
        object = find(object->parent_id());
    }
    return false;
}

void GameObjectContainer::update_world_transforms() {
    sentwin::core::diagnostics::Scope profile(sentwin::core::diagnostics::Stage::TransformBounds);
    hierarchy_.update_world_transforms();
}

void GameObjectContainer::clear() {
    hierarchy_.clear();
    objects_.clear();
}

std::string GameObjectContainer::unique_name(
    const std::string& base_name) const {
    const auto exists = [this](const std::string& candidate) {
        return std::any_of(objects_.begin(), objects_.end(),
            [&candidate](const std::unique_ptr<GameObject>& object) {
                return object && object->name() == candidate;
            });
    };
    if (!exists(base_name)) return base_name;
    const NumberedName numbered = split_numbered_name(base_name);
    for (uint64_t suffix = numbered.next_suffix;; ++suffix) {
        std::string candidate = numbered.base + " (" +
            std::to_string(suffix) + ")";
        if (!exists(candidate)) return candidate;
    }
}

void GameObjectContainer::collect_subtree(
    const GameObjectId& id,
    std::vector<GameObjectId>& result) const {
    const GameObject* object = find(id);
    if (object == nullptr) return;
    result.push_back(id);
    for (const GameObjectId& child_id : object->children()) {
        collect_subtree(child_id, result);
    }
}

std::vector<GameObjectId> GameObjectContainer::root_ids() const {
    std::vector<GameObjectId> result;
    result.reserve(objects_.size());
    for (const auto& object : objects_)
        if (object && !object->parent_id().valid())
            result.push_back(object->id());
    return result;
}

bool GameObjectContainer::reorder_root(
    const GameObjectId& id, size_t sibling_index) {
    auto moved = std::find_if(
        objects_.begin(), objects_.end(),
        [&id](const auto& object) { return object && object->id() == id; });
    if (moved == objects_.end() || (*moved)->parent_id().valid()) return false;
    std::unique_ptr<GameObject> object = std::move(*moved);
    objects_.erase(moved);

    size_t root_index = 0;
    auto insertion = objects_.end();
    for (auto iterator = objects_.begin(); iterator != objects_.end(); ++iterator) {
        if (!(*iterator)->parent_id().valid()) {
            if (root_index == sibling_index) {
                insertion = iterator;
                break;
            }
            ++root_index;
        }
    }
    objects_.insert(insertion, std::move(object));
    return true;
}
