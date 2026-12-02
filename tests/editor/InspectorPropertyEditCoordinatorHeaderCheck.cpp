#include "editor/InspectorPropertyEditCoordinator.h"
#include <type_traits>
class EditorLayer;
template<class T> concept CompletePropertyType = requires { sizeof(T); };
static_assert(!CompletePropertyType<EditorLayer>);
static_assert(std::is_empty_v<sentwin::editor::InspectorPropertyEditCoordinator>);
