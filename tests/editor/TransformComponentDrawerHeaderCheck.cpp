#include "editor/TransformComponentDrawer.h"
class EditorLayer;
template<class T> concept CompleteTransformDrawerType = requires { sizeof(T); };
static_assert(!CompleteTransformDrawerType<EditorLayer>);
