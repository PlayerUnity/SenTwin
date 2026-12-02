#include "editor/InspectorPanel.h"
#include "editor/InspectorObjectController.h"
#include "editor/BehaviorComponentDrawer.h"
#include "editor/InspectorPrefabSection.h"
#include <type_traits>
class EditorLayer;
template<class T,class=void>struct inspector_complete:std::false_type{};
template<class T>struct inspector_complete<T,std::void_t<decltype(sizeof(T))>>:std::true_type{};
static_assert(!inspector_complete<EditorLayer>::value);
