#include "editor/DirectionalLightComponentDrawer.h"
class EditorLayer;
template<class T> concept CompleteLightType = requires { sizeof(T); };
static_assert(!CompleteLightType<EditorLayer>);
