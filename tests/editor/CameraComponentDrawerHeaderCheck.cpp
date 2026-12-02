#include "editor/CameraComponentDrawer.h"
#include <type_traits>
class EditorLayer;
template<class T> concept CompleteCameraType = requires { sizeof(T); };
static_assert(!CompleteCameraType<EditorLayer>);
static_assert(!std::is_pointer_v<sentwin::editor::InspectorPropertyTarget>);
