#include "editor/ScriptComponentDrawer.h"
#include <type_traits>
class EditorLayer;
namespace sentwin::editor { class ScriptCompilationService; }
namespace sentwin::runtime { class CSharpScriptRuntime; }
template<class T,class=void>struct script_type_complete:std::false_type{};
template<class T>struct script_type_complete<T,std::void_t<decltype(sizeof(T))>>:std::true_type{};
static_assert(!script_type_complete<EditorLayer>::value);
static_assert(!script_type_complete<sentwin::editor::ScriptCompilationService>::value);
static_assert(!script_type_complete<sentwin::runtime::CSharpScriptRuntime>::value);
