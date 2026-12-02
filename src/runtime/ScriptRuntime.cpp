#include "ScriptRuntime.h"

namespace sentwin::runtime {

void apply_script_load_result(
    sentwin::scene::ScriptComponent& component,
    const ScriptLoadResult& result,
    std::uint64_t expected_request_generation) {
    using State = sentwin::scene::ScriptRuntimeState;
    if (result.request_generation != expected_request_generation ||
        result.status == ScriptResultStatus::GenerationExpired) {
        component.set_runtime_status(State::Expired, result.diagnostic);
        return;
    }
    if (result.success()) {
        component.set_runtime_status(State::Ready);
        return;
    }
    if (result.status == ScriptResultStatus::AssetMissing ||
        result.status == ScriptResultStatus::TypeMissing) {
        component.set_runtime_status(State::Missing, result.diagnostic);
        return;
    }
    component.set_runtime_status(State::Failed, result.diagnostic);
}
namespace {

class ScriptBehaviorAdapter final : public IRuntimeBehavior {
public:
    ScriptBehaviorAdapter(std::shared_ptr<IScriptModule> module,
        sentwin::scene::ScriptComponent component,
        std::shared_ptr<IScriptBehaviorFactory> factory,
        std::uint64_t expected_generation)
        : module_(std::move(module)), component_(std::move(component)),
          factory_(std::move(factory)), expected_generation_(expected_generation) {}

    ~ScriptBehaviorAdapter() override {
        if (handle_.valid()) factory_->release_instance(handle_);
    }

    RuntimeBehaviorResult on_awake(RuntimeBehaviorContext& context) override {
        if (module_->generation() != expected_generation_)
            return expired();
        auto created = factory_->create_instance(
            component_, expected_generation_, context);
        if (!created.success() || !created.handle.valid())
            return RuntimeBehaviorResult::failed(
                created.diagnostic.empty() ? "Script instance creation failed"
                                           : created.diagnostic,
                created.status == ScriptResultStatus::GenerationExpired
                    ? RuntimeBehaviorStatus::AsyncResultExpired
                    : RuntimeBehaviorStatus::CallbackFailed);
        handle_ = created.handle;
        return invoke(ScriptLifecycleCallback::Awake, context);
    }
    RuntimeBehaviorResult on_enable(RuntimeBehaviorContext& c) override { return invoke(ScriptLifecycleCallback::Enable, c); }
    RuntimeBehaviorResult on_start(RuntimeBehaviorContext& c) override { return invoke(ScriptLifecycleCallback::Start, c); }
    RuntimeBehaviorResult on_fixed_update(RuntimeBehaviorContext& c) override { return invoke(ScriptLifecycleCallback::FixedUpdate, c); }
    RuntimeBehaviorResult on_update(RuntimeBehaviorContext& c) override { return invoke(ScriptLifecycleCallback::Update, c); }
    RuntimeBehaviorResult on_late_update(RuntimeBehaviorContext& c) override { return invoke(ScriptLifecycleCallback::LateUpdate, c); }
    RuntimeBehaviorResult on_disable(RuntimeBehaviorContext& c) override { return invoke(ScriptLifecycleCallback::Disable, c); }
    RuntimeBehaviorResult on_ui_pointer_event(RuntimeBehaviorContext& c,
        const ui::UIPointerEvent& event) override {
        const auto callback=event.type==ui::UIPointerEventType::Click?ScriptLifecycleCallback::UIButtonClick:
            event.type==ui::UIPointerEventType::TextChanged?ScriptLifecycleCallback::UIInputFieldChanged:
            event.type==ui::UIPointerEventType::TextEndEdit?ScriptLifecycleCallback::UIInputFieldEndEdit:ScriptLifecycleCallback::UIInputFieldSubmit;
        if (event.type != ui::UIPointerEventType::Click && event.type!=ui::UIPointerEventType::TextChanged &&
            event.type!=ui::UIPointerEventType::TextEndEdit && event.type!=ui::UIPointerEventType::TextSubmit)
            return RuntimeBehaviorResult::no_change();
        c.ui_pointer_event = &event;
        const auto result = invoke(callback, c);
        c.ui_pointer_event = nullptr;
        return result;
    }
    RuntimeBehaviorResult on_collision_enter(RuntimeBehaviorContext& c,
        const sentwin::physics::PhysicsContactEvent& e) override {
        return invoke_contact(ScriptLifecycleCallback::CollisionEnter, c, e);
    }
    RuntimeBehaviorResult on_collision_stay(RuntimeBehaviorContext& c,
        const sentwin::physics::PhysicsContactEvent& e) override {
        return invoke_contact(ScriptLifecycleCallback::CollisionStay, c, e);
    }
    RuntimeBehaviorResult on_collision_exit(RuntimeBehaviorContext& c,
        const sentwin::physics::PhysicsContactEvent& e) override {
        return invoke_contact(ScriptLifecycleCallback::CollisionExit, c, e);
    }
    RuntimeBehaviorResult on_trigger_enter(RuntimeBehaviorContext& c,
        const sentwin::physics::PhysicsContactEvent& e) override {
        return invoke_contact(ScriptLifecycleCallback::TriggerEnter, c, e);
    }
    RuntimeBehaviorResult on_trigger_stay(RuntimeBehaviorContext& c,
        const sentwin::physics::PhysicsContactEvent& e) override {
        return invoke_contact(ScriptLifecycleCallback::TriggerStay, c, e);
    }
    RuntimeBehaviorResult on_trigger_exit(RuntimeBehaviorContext& c,
        const sentwin::physics::PhysicsContactEvent& e) override {
        return invoke_contact(ScriptLifecycleCallback::TriggerExit, c, e);
    }
    RuntimeBehaviorResult on_destroy(RuntimeBehaviorContext& c) override {
        auto result = invoke(ScriptLifecycleCallback::Destroy, c);
        if (handle_.valid()) {
            factory_->release_instance(handle_);
            handle_ = {};
        }
        return result;
    }

private:
    RuntimeBehaviorResult invoke_contact(ScriptLifecycleCallback callback,
        RuntimeBehaviorContext& context,
        const sentwin::physics::PhysicsContactEvent& event) {
        context.physics_contact = &event;
        auto result = invoke(callback, context);
        context.physics_contact = nullptr;
        return result;
    }
    RuntimeBehaviorResult expired() const {
        return RuntimeBehaviorResult::failed(
            "Script module generation expired",
            RuntimeBehaviorStatus::AsyncResultExpired);
    }
    RuntimeBehaviorResult invoke(
        ScriptLifecycleCallback callback, RuntimeBehaviorContext& context) {
        if (!handle_.valid())
            return RuntimeBehaviorResult::failed("Script instance handle is invalid");
        if (module_->generation() != expected_generation_ ||
            handle_.generation != expected_generation_) return expired();
        return factory_->invoke(handle_, callback, context);
    }

    std::shared_ptr<IScriptModule> module_;
    sentwin::scene::ScriptComponent component_;
    std::shared_ptr<IScriptBehaviorFactory> factory_;
    std::uint64_t expected_generation_ = 0;
    ScriptInstanceHandle handle_;
};

} // namespace

std::unique_ptr<IRuntimeBehavior> create_script_behavior_adapter(
    std::shared_ptr<IScriptModule> module,
    sentwin::scene::ScriptComponent component,
    std::uint64_t expected_generation,
    std::string* diagnostic) {
    if (!module || expected_generation == 0 ||
        module->asset_uuid() != component.script_asset_uuid() ||
        module->type_id() != component.script_type_id()) {
        if (diagnostic) *diagnostic = "Script module identity does not match ScriptComponent";
        return nullptr;
    }
    auto factory = module->behavior_factory();
    if (!factory) {
        if (diagnostic) *diagnostic = "Script module has no Behavior factory";
        return nullptr;
    }
    return std::make_unique<ScriptBehaviorAdapter>(
        std::move(module), std::move(component), std::move(factory),
        expected_generation);
}

} // namespace sentwin::runtime
