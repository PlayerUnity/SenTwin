#pragma once
#include "ScriptCompileJob.h"

namespace sentwin::editor {
struct ScriptCompilationFeedback {
    const char* label = "C# idle";
    bool busy = false, failed = false, retry_play = false;
    bool current = false;
    std::size_t errors = 0, warnings = 0;
    double elapsed_seconds = 0;
    std::string detail;
};
inline ScriptCompilationFeedback script_compilation_feedback(ScriptCompileJobState state,
    bool waiting_stop, bool checking, bool play_check, bool current, bool failed,
    std::size_t errors, std::size_t warnings) {
    ScriptCompilationFeedback result;
    result.current = current;
    result.errors = errors; result.warnings = warnings;
    if (waiting_stop) { result.label = "C# ready after Stop"; result.busy = true; }
    else if (state == ScriptCompileJobState::Queued) { result.label = "C# queued"; result.busy = true; }
    else if (state == ScriptCompileJobState::CollectingSources) { result.label = "C# collecting sources"; result.busy = true; }
    else if (state == ScriptCompileJobState::Compiling) { result.label = "C# compiling"; result.busy = true; }
    else if (state == ScriptCompileJobState::Publishing) { result.label = "C# validating / publishing"; result.busy = true; }
    else if (failed || state == ScriptCompileJobState::Failed) {
        result.label = "C# compile failed"; result.failed = true;
        if (!result.errors) result.errors = 1;
    } else if (play_check) {
        result.label = current ? "C# checked - click Play again" : "C# checking for Play";
        result.busy = !current; result.retry_play = current;
    } else if (checking) { result.label = "C# checking changes"; result.busy = true; }
    else if (state == ScriptCompileJobState::Completed) result.label = "C# up to date";
    else if (state == ScriptCompileJobState::Cancelled) result.label = "C# cancelled";
    return result;
}
}
