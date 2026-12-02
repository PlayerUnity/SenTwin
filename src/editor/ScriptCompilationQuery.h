#pragma once

#include "../runtime/ScriptAssemblyCatalog.h"

// Compatibility names. Runtime consumes published assemblies, not the
// Editor compiler/task service. Existing Editor overrides keep their ABI.
namespace sentwin::editor {
using runtime::ScriptCompilationSnapshot;
using runtime::IScriptCompilationQuery;
} // namespace sentwin::editor
