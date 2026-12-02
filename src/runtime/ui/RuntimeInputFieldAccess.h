#pragma once
#include <cstdint>
#include <string>
#include <optional>
#include <string_view>
class GameObjectId;
namespace sentwin::runtime::ui {
struct UiInputFieldData;
enum class RuntimeTextOperation : std::uint32_t { SetText, SetTextSilent, Focus, Blur, Interactable, ReadOnly, Password };
// Explicit callback-scoped read only; never attached to events/diagnostics.
struct RuntimeTextRead { std::uint64_t component_identity=0; std::string text; };
// Synchronously borrowed by the existing mutation sink. Keeps Scene-only tests
// independent of the input controller and never owns a widget or native object.
class IRuntimeTextAccess {
public:
    virtual ~IRuntimeTextAccess()=default;
    virtual void ensure_field(const GameObjectId&,std::uint64_t,const UiInputFieldData&)=0;
    virtual std::optional<std::string> read_text(const GameObjectId&,std::uint64_t) const=0;
    virtual bool set_runtime_text(const GameObjectId&,std::uint64_t,std::string_view,bool)=0;
    virtual void request_focus(const GameObjectId&,std::uint64_t)=0;
    virtual void release_focus(const GameObjectId&)=0;
};
}
