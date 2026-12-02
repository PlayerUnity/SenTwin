#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/EditorTransaction.h"

#include <array>
#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
using namespace sentwin::editor;

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

struct TestResolver final : IEditorCommandTargetResolver {
    bool supports_scene_revision() const override { return true; }
    uint64_t current_scene_revision_state_id() const override {
        return revision_state;
    }
    uint64_t record_scene_command_mutation() override {
        if (fail_revision_update) return 0;
        revision_state = next_revision_state++;
        return revision_state;
    }
    bool restore_scene_command_state(uint64_t state_id) override {
        if (fail_revision_update) return false;
        if (state_id != 0) revision_state = state_id;
        return state_id != 0;
    }
    void report_editor_command_result(const char* operation,
        const EditorCommandResult& result) const override {
        reports.emplace_back(operation ? operation : "", result.category);
    }
    std::unordered_map<std::string, int> values;
    std::vector<std::string> events;
    uint64_t revision_state = 1;
    uint64_t next_revision_state = 2;
    bool fail_revision_update = false;
    mutable std::vector<std::pair<std::string, EditorCommandStatus>> reports;
};

class SetValueCommand final : public IEditorCommand {
public:
    SetValueCommand(std::string name, std::string scene_id,
        std::string target_id, int before, int after,
        std::string merge_key = {}, bool fail_execute = false,
        bool fail_undo = false, bool fail_redo = false,
        EditorCommandClock::time_point timestamp = EditorCommandClock::now(),
        uint32_t property_id = 0,
        EditorCommandMergeSource source = EditorCommandMergeSource::Discrete,
        bool allow_merge = true,
        EditorCommandStatus failure_status = EditorCommandStatus::TargetMissing,
        std::size_t snapshot_bytes = 128,
        std::shared_ptr<int> destruction_count = {})
        : target_id_(std::move(target_id)), before_(before), after_(after),
          fail_execute_(fail_execute), fail_undo_(fail_undo), fail_redo_(fail_redo),
          property_id_(property_id), source_(source), allow_merge_(allow_merge),
          failure_status_(failure_status), snapshot_bytes_(snapshot_bytes),
          destruction_count_(std::move(destruction_count)) {
        metadata_.name = std::move(name);
        metadata_.target_scene_id = std::move(scene_id);
        metadata_.merge_key = std::move(merge_key);
        metadata_.timestamp = timestamp;
    }

    ~SetValueCommand() override {
        if (destruction_count_) ++*destruction_count_;
    }

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }
    std::string diagnostic_target_id() const override { return target_id_; }

    EditorCommandResult execute(EditorCommandContext& context) override {
        if (fail_execute_) return EditorCommandResult::failed("execute failed", failure_status_);
        return set(context, after_, "execute:");
    }

    EditorCommandResult undo(EditorCommandContext& context) override {
        if (fail_undo_) return EditorCommandResult::failed("undo failed", failure_status_);
        return set(context, before_, "undo:");
    }

    EditorCommandResult redo(EditorCommandContext& context) override {
        if (fail_redo_) return EditorCommandResult::failed("redo failed", failure_status_);
        return set(context, after_, "redo:");
    }

    bool try_merge(const IEditorCommand& newer) override {
        const auto* value = dynamic_cast<const SetValueCommand*>(&newer);
        if (!value || value->target_id_ != target_id_ ||
            value->metadata_.merge_key != metadata_.merge_key) return false;
        after_ = value->after_;
        metadata_.timestamp = value->metadata_.timestamp;
        return true;
    }

    bool has_effect() const noexcept override { return before_ != after_; }
    std::size_t estimated_snapshot_bytes() const noexcept override {
        return snapshot_bytes_;
    }

    bool allows_automatic_merge() const noexcept override {
        return allow_merge_ && !metadata_.merge_key.empty();
    }

    std::optional<EditorCommandMergeIdentity> merge_identity() const override {
        if (!allows_automatic_merge()) return std::nullopt;
        return EditorCommandMergeIdentity{
            "project-a", metadata_.target_scene_id, 1, target_id_, 1,
            property_id_, metadata_.merge_key, source_};
    }

private:
    EditorCommandResult set(
        EditorCommandContext& context, int value, const char* operation) {
        auto* resolver = dynamic_cast<TestResolver*>(context.target_resolver);
        if (!resolver) return EditorCommandResult::failed("resolver missing");
        resolver->values[target_id_] = value;
        resolver->events.push_back(std::string(operation) + target_id_);
        return EditorCommandResult::ok();
    }

    EditorCommandMetadata metadata_;
    std::string target_id_; // Stable ID; no target object pointer is retained.
    int before_ = 0;
    int after_ = 0;
    bool fail_execute_ = false;
    bool fail_undo_ = false;
    bool fail_redo_ = false;
    uint32_t property_id_ = 0;
    EditorCommandMergeSource source_ = EditorCommandMergeSource::Discrete;
    bool allow_merge_ = true;
    EditorCommandStatus failure_status_ = EditorCommandStatus::TargetMissing;
    std::size_t snapshot_bytes_ = 128;
    std::shared_ptr<int> destruction_count_;
};

std::unique_ptr<IEditorCommand> command(
    const char* name, const char* scene, const char* target,
    int before, int after, const char* merge_key = "") {
    return std::make_unique<SetValueCommand>(
        name, scene, target, before, after, merge_key);
}
} // namespace

int main() {
    using namespace sentwin::editor;
    bool passed = true;

    const std::array<EditorCommandStatus, 12> unified_statuses{
        EditorCommandStatus::Success,
        EditorCommandStatus::NoChange,
        EditorCommandStatus::TargetMissing,
        EditorCommandStatus::ComponentMissing,
        EditorCommandStatus::AssetMissing,
        EditorCommandStatus::SceneMismatch,
        EditorCommandStatus::ProjectMismatch,
        EditorCommandStatus::InvalidSnapshot,
        EditorCommandStatus::InvalidProperty,
        EditorCommandStatus::AsyncResultExpired,
        EditorCommandStatus::Cancelled,
        EditorCommandStatus::InternalError};
    for (EditorCommandStatus status : unified_statuses) {
        passed &= require(
            std::string(editor_command_status_name(status)).empty() == false,
            "Unified command status has no stable diagnostic name");
    }
    auto invariant_result = EditorCommandResult::failed(
        "invariant diagnostic", EditorCommandStatus::InvalidProperty);
    invariant_result.attach_context(
        "Invariant Command", {"project-a", "scene-a", 1}, "object-a");
    passed &= require(
        invariant_result.command_name == "Invariant Command" &&
        invariant_result.scope.valid() &&
        invariant_result.target_id == "object-a" &&
        invariant_result.diagnostic == "invariant diagnostic",
        "Unified failure result lost command diagnostic context");
    auto cancelled_result = EditorCommandResult::cancelled("user cancelled");
    cancelled_result.attach_context(
        "Cancelled Command", {"project-a", "scene-a", 1}, "object-a");
    passed &= require(cancelled_result.success &&
        cancelled_result.status() == EditorCommandStatus::Cancelled &&
        cancelled_result.diagnostic == "user cancelled",
        "Cancelled result did not preserve unified status or diagnostic");
    TestResolver resolver;
    EditorCommandContext scene_a{"project-a", "scene-a", 1, &resolver};
    EditorCommandContext scene_b{"project-a", "scene-b", 1, &resolver};

    sentwin::assets::AsyncRequestIdentity async_before{
        "project-a", "scene-a", 1, 5, 0, "object-a", 4, 12,
        "model:a", 7, 3};
    auto async_after_undo = async_before;
    ++async_after_undo.request_generation;
    passed &= require(validate_editor_async_result(
            async_before, async_after_undo).category ==
            EditorCommandStatus::AsyncResultExpired,
        "Expired async result did not use the unified command status");

    // Execute order, undo/redo names and state restoration.
    EditorCommandStack stack(8);
    stack.set_scope("project-a", "scene-a");
    const auto first_result = stack.execute(
        command("First", "scene-a", "object-a", 0, 1), scene_a);
    passed &= require(first_result.success &&
        first_result.category == EditorCommandStatus::Success &&
        first_result.command_name == "First" &&
        first_result.scope == scene_a.command_scope() &&
        first_result.target_id == "object-a",
        "First command result did not include unified diagnostic context");
    passed &= require(stack.execute(command("Second", "scene-a", "object-a", 1, 2), scene_a).success,
        "Second command failed");
    passed &= require(resolver.values["object-a"] == 2 && stack.next_undo_name() == "Second",
        "Commands did not execute in order");
    passed &= require(stack.undo(scene_a).success && resolver.values["object-a"] == 1 &&
        stack.next_redo_name() == "Second", "Undo failed");
    passed &= require(stack.redo(scene_a).success && resolver.values["object-a"] == 2,
        "Redo failed");

    // Executing a new command after undo clears redo history.
    passed &= require(stack.undo(scene_a).success, "Undo before redo-clear test failed");
    passed &= require(stack.execute(command("Replacement", "scene-a", "object-a", 1, 7), scene_a).success,
        "Replacement command failed");
    passed &= require(!stack.can_redo(), "New command did not clear Redo history");

    // Clearing Redo must destroy the retained command and release snapshots
    // immediately, rather than waiting for stack shutdown.
    auto redo_snapshot_releases = std::make_shared<int>(0);
    EditorCommandStack redo_lifetime(8);
    redo_lifetime.set_scope("project-a", "scene-a");
    passed &= require(redo_lifetime.execute(
        std::make_unique<SetValueCommand>(
            "Snapshot Owner", "scene-a", "snapshot-owner", 0, 1, "",
            false, false, false, EditorCommandClock::now(), 0,
            EditorCommandMergeSource::Discrete, true,
            EditorCommandStatus::TargetMissing, 4096,
            redo_snapshot_releases), scene_a).success &&
        redo_lifetime.undo(scene_a).success &&
        redo_lifetime.statistics().redo_count == 1 &&
        redo_lifetime.statistics().snapshot_bytes == 4096,
        "Redo snapshot lifetime fixture failed");
    passed &= require(redo_lifetime.execute(command(
        "New Branch", "scene-a", "new-branch", 0, 1), scene_a).success &&
        *redo_snapshot_releases == 1 && !redo_lifetime.can_redo() &&
        redo_lifetime.statistics().snapshot_bytes == 128,
        "Clearing Redo did not immediately release its snapshot");

    // Matching merge keys inside the merge window collapse into one entry.
    const auto merge_time = EditorCommandClock::now();
    EditorCommandStack merging(8, std::chrono::milliseconds(500));
    merging.set_scope("project-a", "scene-a");
    passed &= require(merging.execute(std::make_unique<SetValueCommand>(
        "Rename", "scene-a", "merge-target", 0, 1, "name:merge-target",
        false, false, false, merge_time), scene_a).success,
        "Initial merge command failed");
    passed &= require(merging.execute(std::make_unique<SetValueCommand>(
        "Rename", "scene-a", "merge-target", 1, 2, "name:merge-target",
        false, false, false, merge_time + std::chrono::milliseconds(100)), scene_a).success &&
        merging.undo_count() == 1 && merging.merge_count() == 1,
        "Commands inside the merge window did not merge");
    passed &= require(merging.undo(scene_a).success && resolver.values["merge-target"] == 0,
        "Merged command did not preserve its initial snapshot");

    EditorCommandStack expired_merge(8, std::chrono::milliseconds(50));
    expired_merge.set_scope("project-a", "scene-a");
    passed &= require(expired_merge.execute(std::make_unique<SetValueCommand>(
        "Edit", "scene-a", "expired", 0, 1, "edit:expired",
        false, false, false, merge_time), scene_a).success,
        "Expired merge command 1 failed");
    passed &= require(expired_merge.execute(std::make_unique<SetValueCommand>(
        "Edit", "scene-a", "expired", 1, 2, "edit:expired",
        false, false, false, merge_time + std::chrono::milliseconds(100)), scene_a).success &&
        expired_merge.undo_count() == 2, "Commands outside the merge window merged");

    // Stable identity, source and explicit barriers are all required even
    // when the visible command name and merge key happen to match.
    EditorCommandStack identity_merge(16, std::chrono::milliseconds(500));
    identity_merge.set_scope("project-a", "scene-a");
    passed &= require(identity_merge.execute(std::make_unique<SetValueCommand>(
        "Property", "scene-a", "identity-a", 0, 1, "property:key",
        false, false, false, merge_time, 10), scene_a).success,
        "Identity baseline failed");
    passed &= require(identity_merge.execute(std::make_unique<SetValueCommand>(
        "Property", "scene-a", "identity-a", 1, 2, "property:key",
        false, false, false, merge_time + std::chrono::milliseconds(10), 11),
        scene_a).success && identity_merge.undo_count() == 2,
        "Different PropertyId commands merged");
    passed &= require(identity_merge.execute(std::make_unique<SetValueCommand>(
        "Property", "scene-a", "identity-source", 0, 1, "source:key",
        false, false, false, merge_time, 12,
        EditorCommandMergeSource::Inspector), scene_a).success,
        "Source baseline failed");
    passed &= require(identity_merge.execute(std::make_unique<SetValueCommand>(
        "Property", "scene-a", "identity-source", 1, 2, "source:key",
        false, false, false, merge_time + std::chrono::milliseconds(10), 12,
        EditorCommandMergeSource::Gizmo), scene_a).success &&
        identity_merge.undo_count() == 4,
        "Different edit sources merged");
    identity_merge.break_merge_chain();
    passed &= require(identity_merge.execute(std::make_unique<SetValueCommand>(
        "Property", "scene-a", "identity-source", 2, 3, "source:key",
        false, false, false, merge_time + std::chrono::milliseconds(20), 12,
        EditorCommandMergeSource::Gizmo), scene_a).success &&
        identity_merge.undo_count() == 5,
        "Save/explicit merge barrier did not isolate commands");
    passed &= require(identity_merge.execute(std::make_unique<SetValueCommand>(
        "Structural", "scene-a", "structure", 0, 1, "structure:key",
        false, false, false, merge_time, 0,
        EditorCommandMergeSource::Discrete, false), scene_a).success,
        "Non-mergeable structural command failed");
    passed &= require(identity_merge.execute(std::make_unique<SetValueCommand>(
        "Structural", "scene-a", "structure", 1, 2, "structure:key",
        false, false, false, merge_time + std::chrono::milliseconds(10), 0,
        EditorCommandMergeSource::Discrete, false), scene_a).success &&
        identity_merge.undo_count() == 7,
        "Commands which disallow merging were merged");

    // A continuous transaction is one history entry; cancel restores before.
    EditorCommandStack transaction_stack(8);
    transaction_stack.set_scope("project-a", "scene-a");
    EditorTransaction transaction;
    passed &= require(transaction.begin(
        command("Move", "scene-a", "object-t", 0, 1, "transform:object-t"), scene_a).success,
        "Transaction begin failed");
    passed &= require(transaction.update(
        command("Move", "scene-a", "object-t", 1, 2, "transform:object-t"), scene_a).success,
        "Transaction update 1 failed");
    passed &= require(transaction.update(
        command("Move", "scene-a", "object-t", 2, 3, "transform:object-t"), scene_a).success,
        "Transaction update 2 failed");
    passed &= require(transaction.commit(transaction_stack, scene_a).success &&
        transaction_stack.undo_count() == 1 && resolver.values["object-t"] == 3,
        "Transaction did not commit as one command");
    passed &= require(transaction_stack.undo(scene_a).success && resolver.values["object-t"] == 0,
        "Transaction undo did not restore the initial snapshot");

    EditorTransaction cancelled;
    passed &= require(cancelled.begin(
        command("Scale", "scene-a", "object-c", 4, 8, "scale:object-c"), scene_a).success,
        "Cancelled transaction begin failed");
    passed &= require(cancelled.cancel(scene_a).success && resolver.values["object-c"] == 4 &&
        transaction_stack.undo_count() == 0,
        "Transaction cancel did not restore state without adding history");

    EditorTransaction disabled_commit;
    passed &= require(disabled_commit.begin(
        command("Rename preview", "scene-a", "disabled-preview", 4, 8, "name:disabled-preview"), scene_a).success,
        "Disabled-commit preview fixture failed");
    transaction_stack.set_accepting_commands(false);
    const auto disabled_result = disabled_commit.commit(transaction_stack, scene_a);
    passed &= require(!disabled_result.success && disabled_result.category == EditorCommandStatus::Cancelled &&
        disabled_commit.active() && transaction_stack.undo_count() == 0 && resolver.values["disabled-preview"] == 8,
        "Preview commit bypassed accepting_commands or lost the pending rollback");
    passed &= require(disabled_commit.cancel(scene_a).success && resolver.values["disabled-preview"] == 4,
        "Disabled-commit preview did not cancel safely");
    transaction_stack.set_accepting_commands(true);

    // Capacity evicts the oldest command.
    EditorCommandStack limited(2);
    limited.set_scope("project-a", "scene-a");
    passed &= require(limited.execute(command("One", "scene-a", "a", 0, 1), scene_a).success,
        "Capacity command One failed");
    passed &= require(limited.execute(command("Two", "scene-a", "b", 0, 2), scene_a).success,
        "Capacity command Two failed");
    passed &= require(limited.execute(command("Three", "scene-a", "c", 0, 3), scene_a).success,
        "Capacity command Three failed");
    passed &= require(limited.undo_count() == 2 && limited.undo(scene_a).success &&
        limited.undo(scene_a).success && !limited.can_undo(), "History capacity was not enforced");
    passed &= require(limited.dropped_count() >= 1,
        "Capacity eviction was not included in Dropped Count");

    EditorCommandStack oversized(256, std::chrono::milliseconds(500), 64);
    oversized.set_scope("project-a", "scene-a");
    auto too_large = std::make_unique<SetValueCommand>(
        "Oversized", "scene-a", "oversized", 0, 1, "", false, false,
        false, EditorCommandClock::now(), 0,
        EditorCommandMergeSource::Discrete, true,
        EditorCommandStatus::TargetMissing, 1024);
    const auto oversized_result = oversized.execute(
        std::move(too_large), scene_a);
    const auto oversized_stats = oversized.statistics();
    passed &= require(oversized_result.success && !oversized.can_undo() &&
        oversized_result.diagnostic.find("not undoable") != std::string::npos &&
        oversized_stats.dropped_count == 1 &&
        oversized_stats.snapshot_bytes == 0,
        "Oversized command was not executed as an explicit non-undoable edit");

    // Failed execute is not recorded; failed undo remains retryable.
    EditorCommandStack errors(8);
    errors.set_scope("project-a", "scene-a");
    auto failed_execute = std::make_unique<SetValueCommand>(
        "Broken Execute", "scene-a", "broken", 0, 1, "", true);
    const auto failed_execute_result =
        errors.execute(std::move(failed_execute), scene_a);
    passed &= require(!failed_execute_result.success &&
        failed_execute_result.category == EditorCommandStatus::TargetMissing &&
        failed_execute_result.command_name == "Broken Execute" &&
        failed_execute_result.scope == scene_a.command_scope() &&
        failed_execute_result.target_id == "broken" &&
        failed_execute_result.diagnostic == "execute failed" &&
        !errors.can_undo() && failed_execute_result.reported,
        "Failed execute lacked context or entered history");
    const uint64_t revision_before_no_change = resolver.revision_state;
    const auto no_change_result = errors.execute(command(
        "No Change", "scene-a", "unchanged", 3, 3), scene_a);
    passed &= require(no_change_result.success &&
        no_change_result.category == EditorCommandStatus::NoChange &&
        no_change_result.command_name == "No Change" &&
        no_change_result.target_id == "unchanged" &&
        resolver.revision_state == revision_before_no_change,
        "NoChange command advanced Revision");
    auto cancelled_command = std::make_unique<SetValueCommand>(
        "Cancelled", "scene-a", "cancelled", 0, 1, "", true, false,
        false, EditorCommandClock::now(), 0,
        EditorCommandMergeSource::Discrete, true,
        EditorCommandStatus::Cancelled);
    passed &= require(!errors.execute(std::move(cancelled_command), scene_a).success &&
        !errors.can_undo(), "Cancelled command entered history");
    auto failed_undo = std::make_unique<SetValueCommand>(
        "Broken Undo", "scene-a", "broken", 0, 1, "", false, true);
    passed &= require(errors.execute(std::move(failed_undo), scene_a).success &&
        !errors.undo(scene_a).success && errors.can_undo(),
        "Failed undo corrupted history");
    passed &= require(errors.skip_next_undo(scene_a).success && !errors.can_undo(),
        "Explicitly skipping a missing undo target did not discard it");
    auto missing_component = std::make_unique<SetValueCommand>(
        "Missing Component", "scene-a", "component-owner", 0, 1, "",
        false, true, false, EditorCommandClock::now(), 0,
        EditorCommandMergeSource::Discrete, true,
        EditorCommandStatus::ComponentMissing);
    passed &= require(errors.execute(std::move(missing_component), scene_a).success &&
        !errors.undo(scene_a).success && errors.can_undo(),
        "ComponentMissing moved the undo cursor");
    errors.clear();
    EditorCommandStack redo_errors(8);
    redo_errors.set_scope("project-a", "scene-a");
    auto failed_redo = std::make_unique<SetValueCommand>(
        "Broken Redo", "scene-a", "redo-broken", 0, 1, "", false, false, true);
    passed &= require(redo_errors.execute(std::move(failed_redo), scene_a).success &&
        redo_errors.undo(scene_a).success && !redo_errors.redo(scene_a).success &&
        redo_errors.can_redo(), "Failed redo corrupted history");
    passed &= require(redo_errors.skip_next_redo(scene_a).success &&
        !redo_errors.can_redo(), "Explicitly skipping a missing redo target failed");

    // Corrupt/internal failures latch the stack until an explicit clear.
    EditorCommandStack dangerous(8);
    dangerous.set_scope("project-a", "scene-a");
    auto corrupt = std::make_unique<SetValueCommand>(
        "Corrupt", "scene-a", "corrupt", 0, 1, "", true, false, false,
        EditorCommandClock::now(), 0, EditorCommandMergeSource::Discrete,
        true, EditorCommandStatus::InvalidSnapshot);
    passed &= require(!dangerous.execute(std::move(corrupt), scene_a).success &&
        dangerous.dangerous_operations_blocked() &&
        !dangerous.execute(command("Blocked", "scene-a", "blocked", 0, 1), scene_a).success,
        "InvalidSnapshot did not block subsequent dangerous operations");
    dangerous.clear();
    passed &= require(!dangerous.dangerous_operations_blocked() &&
        dangerous.execute(command("Recovered", "scene-a", "recovered", 0, 1), scene_a).success,
        "Explicit history clear did not recover a blocked stack");

    EditorCommandStack atomic_revision(8);
    atomic_revision.set_scope("project-a", "scene-a");
    passed &= require(atomic_revision.execute(command(
        "Base", "scene-a", "atomic", 0, 1), scene_a).success &&
        atomic_revision.undo(scene_a).success && atomic_revision.can_redo(),
        "Atomic Revision fixture failed");
    const uint64_t revision_before_failure = resolver.revision_state;
    resolver.fail_revision_update = true;
    passed &= require(!atomic_revision.execute(command(
        "Revision Failure", "scene-a", "atomic", 0, 9), scene_a).success &&
        resolver.values["atomic"] == 0 && atomic_revision.can_redo() &&
        resolver.revision_state == revision_before_failure,
        "Revision failure left Scene or history inconsistent");
    resolver.fail_revision_update = false;

    // Commands cannot cross Scene scope; changing Scene or Project clears history.
    EditorCommandStack isolated(8);
    isolated.set_scope("project-a", "scene-a");
    passed &= require(isolated.execute(command("Scene A", "scene-a", "isolated", 0, 1), scene_a).success,
        "Scene A command failed");
    passed &= require(!isolated.undo(scene_b).success && !isolated.can_undo() &&
        !isolated.can_redo(), "Scene mismatch did not clear invalid history");
    isolated.set_scope("project-a", "scene-b");
    passed &= require(!isolated.can_undo() && !isolated.can_redo(),
        "Scene switch did not clear command history");
    passed &= require(isolated.execute(command("Wrong Scene", "scene-a", "isolated", 0, 1), scene_b).success == false,
        "Wrong Scene command was accepted");
    isolated.set_scope("project-b", "scene-b");
    passed &= require(!isolated.can_undo(), "Project switch did not clear command history");

    // Stable command scope distinguishes the in-memory Scene identity from
    // its replacement/reload generation, including Untitled documents.
    const EditorCommandScope generation_one{
        "project-a", "scene-document:untitled-1", 1};
    const EditorCommandScope generation_two{
        "project-a", "scene-document:untitled-1", 2};
    passed &= require(validate_command_scope(
        generation_one, generation_one).success,
        "Identical stable command scopes were rejected");
    passed &= require(!validate_command_scope(
        generation_one, generation_two).success,
        "Reloaded Scene generation was accepted as the old instance");
    EditorCommandStack scoped(8);
    scoped.set_scope(generation_one);
    EditorCommandContext scoped_context{
        generation_one.project_uuid, generation_one.scene_identity,
        generation_one.scene_generation, &resolver};
    passed &= require(scoped.execute(command(
        "Scoped", generation_one.scene_identity.c_str(), "scope-target", 0, 1),
        scoped_context).success, "Stable scoped command failed");
    EditorCommandContext reloaded_context{
        generation_two.project_uuid, generation_two.scene_identity,
        generation_two.scene_generation, &resolver};
    passed &= require(!scoped.undo(reloaded_context).success && !scoped.can_undo(),
        "Reloaded Scene mismatch did not clear old history");

    EditorCommandStack project_mismatch(8);
    project_mismatch.set_scope(generation_one);
    passed &= require(project_mismatch.execute(command(
        "Project Scoped", generation_one.scene_identity.c_str(),
        "project-target", 0, 1), scoped_context).success,
        "Project mismatch fixture failed");
    EditorCommandContext another_project{
        "project-b", generation_one.scene_identity,
        generation_one.scene_generation, &resolver};
    passed &= require(
        project_mismatch.undo(another_project).status() ==
            EditorCommandStatus::ProjectMismatch &&
        !project_mismatch.can_undo() && !project_mismatch.can_redo(),
        "ProjectMismatch did not reject execution and clear history");
    scoped.set_scope(generation_two);
    passed &= require(!scoped.can_undo() &&
        scoped.current_command_scope() == generation_two,
        "Beginning a new Scene generation did not isolate history");

    EditorCommandStack closing_stack(8);
    closing_stack.set_scope(generation_one);
    closing_stack.set_accepting_commands(false);
    passed &= require(!closing_stack.execute(command(
        "Closing", generation_one.scene_identity.c_str(),
        "closing-target", 0, 1), scoped_context).success &&
        !closing_stack.can_undo(),
        "Project Closing accepted a new Scene command");
    closing_stack.set_accepting_commands(true);
    passed &= require(closing_stack.execute(command(
        "Loaded", generation_one.scene_identity.c_str(),
        "closing-target", 0, 1), scoped_context).success,
        "Restoring Loaded state did not re-enable Scene commands");

    return passed ? 0 : 1;
}
