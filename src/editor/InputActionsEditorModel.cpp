#include "InputActionsEditorModel.h"

#include "../assets/AssetUuid.h"
#include "../input/InputActionRuntime.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace sentwin::editor {
namespace {
template<class T> bool move_item(std::vector<T>& values, std::size_t from, std::size_t to) {
    if (from >= values.size() || to >= values.size() || from == to) return false;
    T value = std::move(values[from]);
    values.erase(values.begin() + static_cast<std::ptrdiff_t>(from));
    values.insert(values.begin() + static_cast<std::ptrdiff_t>(to), std::move(value));
    return true;
}

input::InputCompositePart part_for(input::InputCompositeType type, int index) {
    if (type == input::InputCompositeType::Axis1D)
        return index == 0 ? input::InputCompositePart::Negative : input::InputCompositePart::Positive;
    constexpr input::InputCompositePart parts[] = {input::InputCompositePart::Up,
        input::InputCompositePart::Down, input::InputCompositePart::Left,
        input::InputCompositePart::Right};
    return parts[index];
}
}

bool InputActionsEditorModel::open(const core::ProjectContext& project,
    const std::filesystem::path& path, std::string* error) {
    input::InputActionAsset loaded;
    const auto result = assets::InputActionAssetSerializer::load(project, path, loaded);
    if (!result.success()) {
        if (error) *error = result.message + (result.diagnostic.empty() ? "" : ": " + result.diagnostic);
        return false;
    }
    project_ = project; path_ = path.lexically_normal(); baseline_ = loaded;
    working_ = std::move(loaded); open_ = true; dirty_ = false; missing_ = false;
    validation_dirty_ = true;
    return true;
}

bool InputActionsEditorModel::save(std::string* error) {
    if (!open_ || missing_) { if (error) *error = "Input Action Asset is not available"; return false; }
    const auto warnings = validate();
    if (!warnings.empty()) { if (error) *error = warnings.front().message; return false; }
    const auto result = assets::InputActionAssetSerializer::save(project_, working_, path_);
    if (!result.success()) { if (error) *error = result.message; return false; }
    baseline_ = working_; dirty_ = false; return true;
}

void InputActionsEditorModel::discard() { if (!open_) return; working_ = baseline_; dirty_ = false; validation_dirty_ = true; }
bool InputActionsEditorModel::close(InputActionsCloseDecision decision, std::string* error) {
    if (!open_) return true;
    if (dirty_ && decision == InputActionsCloseDecision::Cancel) return false;
    if (dirty_ && decision == InputActionsCloseDecision::Save && !save(error)) return false;
    if (dirty_ && decision == InputActionsCloseDecision::Discard) discard();
    project_closed(); return true;
}
void InputActionsEditorModel::project_closed() noexcept {
    project_ = {}; path_.clear(); baseline_ = {}; working_ = {};
    open_ = dirty_ = missing_ = false; validation_dirty_ = true; validation_cache_.clear();
}
void InputActionsEditorModel::asset_deleted(const std::filesystem::path& path) noexcept {
    if (open_ && path.lexically_normal() == path_) missing_ = true;
}
void InputActionsEditorModel::asset_moved(const std::filesystem::path& source, const std::filesystem::path& destination) {
    if (!open_) return;
    const auto relative = path_.lexically_relative(source.lexically_normal());
    if (relative.empty() || relative.is_absolute() || *relative.begin() == "..") return;
    path_ = (relative == "." ? destination : destination / relative).lexically_normal();
}

std::size_t InputActionsEditorModel::add_map(std::string name) {
    input::InputActionMapDefinition map; map.uuid = generate_asset_uuid(); map.name = std::move(name);
    working_.maps.push_back(std::move(map)); changed(); return working_.maps.size()-1;
}
bool InputActionsEditorModel::remove_map(std::size_t i) { if(i>=working_.maps.size())return false;working_.maps.erase(working_.maps.begin()+i);changed();return true; }
bool InputActionsEditorModel::rename_map(std::size_t i,std::string n){if(i>=working_.maps.size()||n.empty())return false;working_.maps[i].name=std::move(n);changed();return true;}
bool InputActionsEditorModel::move_map(std::size_t f,std::size_t t){if(!move_item(working_.maps,f,t))return false;changed();return true;}
std::size_t InputActionsEditorModel::add_action(std::size_t m,std::string name){if(m>=working_.maps.size())return std::size_t(-1);input::InputActionDefinition a;a.uuid=generate_asset_uuid();a.name=std::move(name);working_.maps[m].actions.push_back(std::move(a));changed();return working_.maps[m].actions.size()-1;}
bool InputActionsEditorModel::remove_action(std::size_t m,std::size_t a){if(m>=working_.maps.size()||a>=working_.maps[m].actions.size())return false;working_.maps[m].actions.erase(working_.maps[m].actions.begin()+a);changed();return true;}
bool InputActionsEditorModel::rename_action(std::size_t m,std::size_t a,std::string n){if(m>=working_.maps.size()||a>=working_.maps[m].actions.size()||n.empty())return false;working_.maps[m].actions[a].name=std::move(n);changed();return true;}
bool InputActionsEditorModel::move_action(std::size_t m,std::size_t f,std::size_t t){if(m>=working_.maps.size()||!move_item(working_.maps[m].actions,f,t))return false;changed();return true;}
input::InputExpectedControlType InputActionsEditorModel::expected(input::InputValueType t) noexcept {return t==input::InputValueType::Button?input::InputExpectedControlType::Button:t==input::InputValueType::Axis1D?input::InputExpectedControlType::Axis1D:input::InputExpectedControlType::Vector2;}
bool InputActionsEditorModel::set_action_type(std::size_t m,std::size_t a,input::InputValueType t){if(m>=working_.maps.size()||a>=working_.maps[m].actions.size())return false;auto& x=working_.maps[m].actions[a];x.value_type=t;x.expected_control_type=expected(t);changed();return true;}
std::size_t InputActionsEditorModel::add_binding(std::size_t m,std::size_t a,std::string p){if(m>=working_.maps.size()||a>=working_.maps[m].actions.size())return std::size_t(-1);input::InputBindingDefinition b;b.uuid=generate_asset_uuid();b.control_path=std::move(p);auto& bs=working_.maps[m].actions[a].bindings;bs.push_back(std::move(b));changed();return bs.size()-1;}
bool InputActionsEditorModel::add_composite(std::size_t m,std::size_t a,input::InputCompositeType t){if(t==input::InputCompositeType::None||m>=working_.maps.size()||a>=working_.maps[m].actions.size())return false;auto& action=working_.maps[m].actions[a];set_action_type(m,a,t==input::InputCompositeType::Axis1D?input::InputValueType::Axis1D:input::InputValueType::Axis2D);const int count=t==input::InputCompositeType::Axis1D?2:4;for(int i=0;i<count;++i){input::InputBindingDefinition b;b.uuid=generate_asset_uuid();b.control_path="<Keyboard>/space";b.composite_type=t;b.composite_part=part_for(t,i);action.bindings.push_back(std::move(b));}changed();return true;}
bool InputActionsEditorModel::remove_binding(std::size_t m,std::size_t a,std::size_t b){if(m>=working_.maps.size()||a>=working_.maps[m].actions.size()||b>=working_.maps[m].actions[a].bindings.size())return false;working_.maps[m].actions[a].bindings.erase(working_.maps[m].actions[a].bindings.begin()+b);changed();return true;}
bool InputActionsEditorModel::move_binding(std::size_t m,std::size_t a,std::size_t f,std::size_t t){if(m>=working_.maps.size()||a>=working_.maps[m].actions.size()||!move_item(working_.maps[m].actions[a].bindings,f,t))return false;changed();return true;}
bool InputActionsEditorModel::set_binding(std::size_t m,std::size_t a,std::size_t b,std::string p,float s,bool inv){if(m>=working_.maps.size()||a>=working_.maps[m].actions.size()||b>=working_.maps[m].actions[a].bindings.size()||!std::isfinite(s))return false;auto& x=working_.maps[m].actions[a].bindings[b];x.control_path=std::move(p);x.scale=s;x.invert=inv;changed();return true;}

const std::vector<InputActionsEditorWarning>& InputActionsEditorModel::validate() const {
    if (!validation_dirty_) return validation_cache_;
    validation_cache_.clear();
    for(const auto& map:working_.maps){std::unordered_map<std::string,int> names;for(const auto& action:map.actions)if(++names[action.name]>1)validation_cache_.push_back({"Duplicate Action name in Map: "+action.name,action.uuid});}
    std::unordered_map<std::string,int> map_names;for(const auto& map:working_.maps)if(++map_names[map.name]>1)validation_cache_.push_back({"Duplicate Action Map name: "+map.name,map.uuid});
    input::InputActionRuntime runtime;std::string error;if(!runtime.set_asset(working_,{},&error))validation_cache_.push_back({error,{}});
    validation_dirty_ = false;
    return validation_cache_;
}
} // namespace sentwin::editor
