#pragma once

#include "RuntimeUIPointerEventSystem.h"
#include "TextEditModel.h"
#include "RuntimeInputFieldAccess.h"
#include "UITextEditGeometry.h"
#include "../../input/TextEditingPlatform.h"
#include <unordered_map>

namespace sentwin::runtime::ui {
struct UiPointerProjectionFrame;

struct UiInputFieldCandidate {
    GameObjectId id;
    std::uint64_t component_identity = 0;
    UiInputFieldData data;
};
struct UiInputFieldFrameResult {
    std::vector<UiInputFieldPresentation> presentation;
    bool consume_keyboard = false;
    bool consume_left = false;
    std::vector<UiInputFieldEvent> events;
    bool clipboard_failed = false;
};

// One text focus authority per Runtime UI instance. Values only, no Scene borrow.
class RuntimeUIInputFieldSystem : public IRuntimeTextAccess {
public:
    UiInputFieldFrameResult evaluate(const UIPointerScope&, std::span<const UiInputFieldCandidate>,
        std::span<const UIDrawCommand>, UiVec2 viewport, const sentwin::input::RoutedInputFrame&,
        std::span<const UiTextEditGeometry> geometry = {},
        sentwin::input::ITextEditingPlatform* platform = nullptr, double monotonic_seconds = 0.0,
        const UiPointerProjectionFrame* projection = nullptr);
    void reset();
    void blur() noexcept;
    void ensure_field(const GameObjectId&,std::uint64_t,const UiInputFieldData&) override;
    std::optional<std::string> read_text(const GameObjectId& id,std::uint64_t instance) const override;
    bool set_runtime_text(const GameObjectId& id,std::uint64_t instance,std::string_view text,bool notify) override;
    void request_focus(const GameObjectId& id,std::uint64_t instance) override { pending_focus_={{id,instance}}; }
    void release_focus(const GameObjectId& id) override {
        if(focused_==id) {
            const auto found=entries_.find(id);
            if(found!=entries_.end())pending_events_.push_back({UiInputFieldEventType::EndEdit,id,found->second.component_identity,0});
            blur();
        }
    }
    const GameObjectId& focused() const noexcept { return focused_; }
private:
    struct Entry {
        std::uint64_t component_identity;
        UiInputFieldData config;
        TextEditModel model;
        std::uint64_t text_revision = 1;
        float scroll_x = 0;
        std::string focus_baseline; // Ordinary fields only; password cancellation clears.
        std::optional<UiVec2> pending_pointer;
        bool pending_extend = false;
        std::optional<UIDrawCommand> press_shape; // Owned hit geometry; cancels drag on re-layout.
        bool revealed=false;
        std::shared_ptr<const SensitiveTextDisplay> reveal_display;
        std::uint64_t reveal_revision=0;
    };
    std::unordered_map<GameObjectId, Entry> entries_;
    GameObjectId focused_;
    UIPointerScope scope_;
    std::uint64_t last_frame_ = 0;
    bool has_scope_ = false;
    bool owns_left_ = false;
    bool dragging_ = false;
    sentwin::input::SenTwinKey repeat_key_ = sentwin::input::SenTwinKey::Unknown;
    double repeat_at_ = 0;
    double last_time_ = 0;
    std::uint64_t platform_session_ = 0;
    std::vector<UiInputFieldEvent> pending_events_;
    std::optional<std::pair<GameObjectId,std::uint64_t>> pending_focus_;
};

} // namespace sentwin::runtime::ui
