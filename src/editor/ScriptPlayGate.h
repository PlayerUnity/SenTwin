#pragma once
#include "ScriptCompileJob.h"
namespace sentwin::editor {
enum class ScriptPlayReadiness { Ready, Checking, Compiling, Failed };
inline ScriptPlayReadiness script_play_readiness(ScriptCompileJobState state,
    bool latest_failed, bool pending_events, bool integrity_current) {
    if (pending_events || state == ScriptCompileJobState::Queued || state == ScriptCompileJobState::CollectingSources ||
        state == ScriptCompileJobState::Compiling || state == ScriptCompileJobState::Publishing) return ScriptPlayReadiness::Compiling;
    if (latest_failed || state == ScriptCompileJobState::Failed) return ScriptPlayReadiness::Failed;
    return integrity_current ? ScriptPlayReadiness::Ready : ScriptPlayReadiness::Checking;
}
}
