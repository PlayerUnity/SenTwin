#include "../../src/editor/EditorCommandStack.h"
#include "../../src/editor/EditorTransaction.h"

#include <iostream>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace {
using namespace nexus::editor;

bool require(bool condition, const char* message) {
    if (!condition) std::cerr << message << '\n';
    return condition;
}

struct TestResolver final : IEditorCommandTargetResolver {
    std::unordered_map<std::string, int> values;
    std::vector<std::string> events;
};

class SetValueCommand final : public IEditorCommand {
public:
    SetValueCommand(std::string name, std::string scene_id,
        std::string target_id, int before, int after,
        std::string merge_key = {}, bool fail_execute = false,
        bool fail_undo = false, bool fail_redo = false,
        EditorCommandClock::time_point timestamp = EditorCommandClock::now())
        : target_id_(std::move(target_id)), before_(before), after_(after),
          fail_execute_(fail_execute), fail_undo_(fail_undo), fail_redo_(fail_redo) {
        metadata_.name = std::move(name);
        metadata_.target_scene_id = std::move(scene_id);
        metadata_.merge_key = std::move(merge_key);
        metadata_.timestamp = timestamp;
    }

    const EditorCommandMetadata& metadata() const noexcept override {
        return metadata_;
    }

    EditorCommandResult execute(EditorCommandContext& context) override {
        if (fail_execute_) return EditorCommandResult::failed("execute failed");
        return set(context, after_, "execute:");
    }

    EditorCommandResult undo(EditorCommandContext& context) override {
        if (fail_undo_) return EditorCommandResult::failed("undo failed");
        return set(context, before_, "undo:");
    }

    EditorCommandResult redo(EditorCommandContext& context) override {
        if (fail_redo_) return EditorCommandResult::failed("redo failed");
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
};

std::unique_ptr<IEditorCommand> command(
    const char* name, const char* scene, const char* target,
    int before, int after, const char* merge_key = "") {
    return std::make_unique<SetValueCommand>(
        name, scene, target, before, after, merge_key);
}
} // namespace

int main() {
    using namespace nexus::editor;
    bool passed = true;
    TestResolver resolver;
    EditorCommandContext scene_a{"project-a", "scene-a", 1, &resolver};
    EditorCommandContext scene_b{"project-a", "scene-b", 1, &resolver};

    // Execute order, undo/redo names and state restoration.
    EditorCommandStack stack(8);
    stack.set_scope("project-a", "scene-a");
    passed &= require(stack.execute(command("First", "scene-a", "object-a", 0, 1), scene_a).success,
        "First command failed");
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
        merging.undo_count() == 1, "Commands inside the merge window did not merge");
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

    // Failed execute is not recorded; failed undo remains retryable.
    EditorCommandStack errors(8);
    errors.set_scope("project-a", "scene-a");
    auto failed_execute = std::make_unique<SetValueCommand>(
        "Broken Execute", "scene-a", "broken", 0, 1, "", true);
    passed &= require(!errors.execute(std::move(failed_execute), scene_a).success &&
        !errors.can_undo(), "Failed execute entered history");
    auto failed_undo = std::make_unique<SetValueCommand>(
        "Broken Undo", "scene-a", "broken", 0, 1, "", false, true);
    passed &= require(errors.execute(std::move(failed_undo), scene_a).success &&
        !errors.undo(scene_a).success && errors.can_undo(),
        "Failed undo corrupted history");
    EditorCommandStack redo_errors(8);
    redo_errors.set_scope("project-a", "scene-a");
    auto failed_redo = std::make_unique<SetValueCommand>(
        "Broken Redo", "scene-a", "redo-broken", 0, 1, "", false, false, true);
    passed &= require(redo_errors.execute(std::move(failed_redo), scene_a).success &&
        redo_errors.undo(scene_a).success && !redo_errors.redo(scene_a).success &&
        redo_errors.can_redo(), "Failed redo corrupted history");

    // Commands cannot cross Scene scope; changing Scene or Project clears history.
    EditorCommandStack isolated(8);
    isolated.set_scope("project-a", "scene-a");
    passed &= require(isolated.execute(command("Scene A", "scene-a", "isolated", 0, 1), scene_a).success,
        "Scene A command failed");
    passed &= require(!isolated.undo(scene_b).success && isolated.can_undo(),
        "A command executed against the wrong Scene");
    isolated.set_scope("project-a", "scene-b");
    passed &= require(!isolated.can_undo() && !isolated.can_redo(),
        "Scene switch did not clear command history");
    passed &= require(isolated.execute(command("Wrong Scene", "scene-a", "isolated", 0, 1), scene_b).success == false,
        "Wrong Scene command was accepted");
    isolated.set_scope("project-b", "scene-b");
    passed &= require(!isolated.can_undo(), "Project switch did not clear command history");

    return passed ? 0 : 1;
}
