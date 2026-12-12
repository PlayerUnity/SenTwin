#include "GameObject.h"

GameObject::GameObject(std::string name, GameObjectId id)
    : id_(std::move(id)),
      name_(std::move(name)) {
}

bool GameObject::set_parent_id(GameObjectId parent_id) {
    if (parent_id == id_) return false;
    parent_id_ = std::move(parent_id);
    return true;
}

bool GameObject::add_child_id(const GameObjectId& child_id) {
    if (!child_id.valid() || child_id == id_ ||
        std::find(children_.begin(), children_.end(), child_id) !=
            children_.end()) {
        return false;
    }
    children_.push_back(child_id);
    return true;
}

bool GameObject::insert_child_id(const GameObjectId& child_id, size_t index) {
    if (!child_id.valid() || child_id == id_ ||
        std::find(children_.begin(), children_.end(), child_id) != children_.end())
        return false;
    index = std::min(index, children_.size());
    children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(index), child_id);
    return true;
}

bool GameObject::remove_child_id(const GameObjectId& child_id) {
    const auto found =
        std::find(children_.begin(), children_.end(), child_id);
    if (found == children_.end()) return false;
    children_.erase(found);
    return true;
}

Component* GameObject::component(ComponentType type) {
    const auto found = std::find_if(
        components_.begin(),
        components_.end(),
        [type](const std::unique_ptr<Component>& candidate) {
            return candidate->type() == type;
        });
    return found == components_.end() ? nullptr : found->get();
}

const Component* GameObject::component(ComponentType type) const {
    const auto found = std::find_if(
        components_.begin(),
        components_.end(),
        [type](const std::unique_ptr<Component>& candidate) {
            return candidate->type() == type;
        });
    return found == components_.end() ? nullptr : found->get();
}

bool GameObject::remove_component(ComponentType type) {
    const auto found = std::find_if(
        components_.begin(),
        components_.end(),
        [type](const std::unique_ptr<Component>& candidate) {
            return candidate->type() == type;
        });
    if (found == components_.end()) return false;
    components_.erase(found);
    return true;
}

std::unique_ptr<GameObject> GameObject::clone(
    GameObjectId new_id,
    std::string new_name) const {
    auto result = std::make_unique<GameObject>(
        std::move(new_name),
        std::move(new_id));
    result->active_ = active_;
    result->layer_ = layer_;
    result->editor_hidden_ = editor_hidden_;
    for (const std::unique_ptr<Component>& component : components_) {
        if (std::unique_ptr<Component> copy = component->clone()) {
            result->components_.push_back(std::move(copy));
        }
    }
    return result;
}

Component* GameObject::add_component(
    std::unique_ptr<Component> component) {
    if (!component || !accepts_component_type(component->type())) return nullptr;
    Component* result = component.get();
    components_.push_back(std::move(component));
    return result;
}

void GameObject::take_unchanged_components(GameObject& previous, bool mesh_replaced) noexcept {
    editor_hidden_ = previous.editor_hidden_;
    runtime_only_ = previous.runtime_only_;
    for (auto& component : components_) {
        const auto type = component->type();
        if (type == ComponentType::Transform || (mesh_replaced && type == ComponentType::MeshRenderer))
            continue;
        const auto old = std::ranges::find_if(previous.components_,
            [type](const auto& value) { return value->type() == type; });
        if (old != previous.components_.end()) component.swap(*old);
    }
}
