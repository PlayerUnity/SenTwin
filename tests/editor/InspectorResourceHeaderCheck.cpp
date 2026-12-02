#include "editor/InspectorResourceController.h"
#include "editor/ModelComponentDrawer.h"
#include "editor/MeshRendererComponentDrawer.h"
#include <type_traits>
class EditorLayer;
static_assert(std::is_empty_v<sentwin::editor::InspectorResourceController>);
template<class T,class=void> struct complete_type : std::false_type {};
template<class T> struct complete_type<T,std::void_t<decltype(sizeof(T))>> : std::true_type {};
static_assert(!complete_type<EditorLayer>::value);
