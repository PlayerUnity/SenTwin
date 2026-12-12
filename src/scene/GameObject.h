#pragma once

#include "Component.h"
#include "GameObjectId.h"

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class GameObject {
public:
    explicit GameObject(
        std::string name = "GameObject",
        GameObjectId id = GameObjectId::generate());

    GameObject(const GameObject&) = delete;
    GameObject& operator=(const GameObject&) = delete;
    GameObject(GameObject&&) noexcept = default;
    GameObject& operator=(GameObject&&) noexcept = default;

    const GameObjectId& id() const { return id_; }
    const std::string& name() const { return name_; }
    void set_name(std::string name) { name_ = std::move(name); }
    bool active() const { return active_; }
    void set_active(bool active) { active_ = active; }
    std::uint8_t layer() const noexcept { return layer_; }
    bool set_layer(std::uint8_t layer) noexcept {
        if (layer > 31) return false;
        layer_ = layer;
        return true;
    }
    // Editor-only Scene visibility. It is intentionally not serialized as
    // gameplay Active state and must never affect saved runtime behavior.
    bool editor_hidden() const { return editor_hidden_; }
    void set_editor_hidden(bool hidden) { editor_hidden_ = hidden; }
    bool runtime_only() const noexcept { return runtime_only_; }
    void set_runtime_only(bool value) noexcept { runtime_only_ = value; }

    const GameObjectId& parent_id() const { return parent_id_; }
    bool set_parent_id(GameObjectId parent_id);
    void clear_parent() { parent_id_ = {}; }

    const std::vector<GameObjectId>& children() const { return children_; }
    bool add_child_id(const GameObjectId& child_id);
    bool insert_child_id(const GameObjectId& child_id, size_t index);
    bool remove_child_id(const GameObjectId& child_id);

    Component* component(ComponentType type);
    const Component* component(ComponentType type) const;
    bool has_component(ComponentType type) const {
        return component(type) != nullptr;
    }
    bool remove_component(ComponentType type);
    size_t component_count() const { return components_.size(); }
    std::unique_ptr<GameObject> clone(
        GameObjectId new_id,
        std::string new_name) const;
    // Publish a prepared hierarchy without discarding unrelated runtime bindings.
    void take_unchanged_components(GameObject& previous, bool mesh_replaced) noexcept;

    template <std::derived_from<Component> T, typename... Args>
    T* add_component(Args&&... args) {
        auto candidate = std::make_unique<T>(std::forward<Args>(args)...);
        if (!accepts_component_type(candidate->type())) return nullptr;
        T* result = candidate.get();
        components_.push_back(std::move(candidate));
        return result;
    }

    Component* add_component(std::unique_ptr<Component> component);

    template <std::derived_from<Component> T>
    T* component() {
        for (const std::unique_ptr<Component>& candidate : components_) {
            if (T* result = dynamic_cast<T*>(candidate.get())) return result;
        }
        return nullptr;
    }

    template <std::derived_from<Component> T>
    const T* component() const {
        for (const std::unique_ptr<Component>& candidate : components_) {
            if (const T* result =
                    dynamic_cast<const T*>(candidate.get())) {
                return result;
            }
        }
        return nullptr;
    }

private:
    bool accepts_component_type(ComponentType type) const {
        if (has_component(type)) return false;
        if (type == ComponentType::BoxCollider)
            return !has_component(ComponentType::SphereCollider);
        if (type == ComponentType::SphereCollider)
            return !has_component(ComponentType::BoxCollider);
        return true;
    }
    GameObjectId id_;
    std::string name_;
    bool active_ = true;
    std::uint8_t layer_ = 0;
    bool editor_hidden_ = false;
    bool runtime_only_ = false;
    GameObjectId parent_id_;
    std::vector<GameObjectId> children_;
    std::vector<std::unique_ptr<Component>> components_;
};
