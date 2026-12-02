#include "editor/InspectorEditController.h"
#include <type_traits>
class EditorLayer;
template<class T> concept CompleteInspectorEditType = requires { sizeof(T); };
static_assert(!CompleteInspectorEditType<EditorLayer>);
static_assert(std::is_empty_v<sentwin::editor::InspectorEditController>);
