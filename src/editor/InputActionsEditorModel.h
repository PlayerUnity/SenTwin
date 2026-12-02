#pragma once

#include "../assets/input/InputActionAssetSerializer.h"
#include "../core/ProjectContext.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace sentwin::editor {

enum class InputActionsCloseDecision : std::uint8_t { Save, Discard, Cancel };

struct InputActionsEditorWarning {
    std::string message;
    std::string stable_id;
};

class InputActionsEditorModel {
public:
    bool open(const core::ProjectContext& project,
              const std::filesystem::path& path,
              std::string* error = nullptr);
    bool save(std::string* error = nullptr);
    void discard();
    bool close(InputActionsCloseDecision decision, std::string* error = nullptr);
    void project_closed() noexcept;
    void asset_deleted(const std::filesystem::path& path) noexcept;
    void asset_moved(const std::filesystem::path& source, const std::filesystem::path& destination);

    std::size_t add_map(std::string name = "New Action Map");
    bool remove_map(std::size_t index);
    bool rename_map(std::size_t index, std::string name);
    bool move_map(std::size_t from, std::size_t to);
    std::size_t add_action(std::size_t map, std::string name = "New Action");
    bool remove_action(std::size_t map, std::size_t action);
    bool rename_action(std::size_t map, std::size_t action, std::string name);
    bool move_action(std::size_t map, std::size_t from, std::size_t to);
    bool set_action_type(std::size_t map, std::size_t action,
                         input::InputValueType type);
    std::size_t add_binding(std::size_t map, std::size_t action,
                            std::string control_path);
    bool add_composite(std::size_t map, std::size_t action,
                       input::InputCompositeType type);
    bool remove_binding(std::size_t map, std::size_t action,
                        std::size_t binding);
    bool move_binding(std::size_t map, std::size_t action,
                      std::size_t from, std::size_t to);
    bool set_binding(std::size_t map, std::size_t action,
                     std::size_t binding, std::string control_path,
                     float scale, bool invert);

    [[nodiscard]] const std::vector<InputActionsEditorWarning>& validate() const;
    [[nodiscard]] bool open() const noexcept { return open_; }
    [[nodiscard]] bool dirty() const noexcept { return dirty_; }
    [[nodiscard]] bool missing() const noexcept { return missing_; }
    [[nodiscard]] const std::filesystem::path& path() const noexcept { return path_; }
    [[nodiscard]] input::InputActionAsset& asset() noexcept { return working_; }
    [[nodiscard]] const input::InputActionAsset& asset() const noexcept { return working_; }

private:
    static input::InputExpectedControlType expected(input::InputValueType) noexcept;
    void changed() noexcept { dirty_ = true; validation_dirty_ = true; }

    core::ProjectContext project_{};
    std::filesystem::path path_;
    input::InputActionAsset baseline_{};
    input::InputActionAsset working_{};
    bool open_ = false;
    bool dirty_ = false;
    bool missing_ = false;
    mutable bool validation_dirty_ = true;
    mutable std::vector<InputActionsEditorWarning> validation_cache_;
};

} // namespace sentwin::editor
