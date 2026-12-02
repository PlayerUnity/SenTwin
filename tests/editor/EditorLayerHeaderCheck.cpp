#include "editor/EditorLayer.h"
#include <type_traits>

static_assert(sizeof(EditorLayer) > 0);
static_assert(std::is_destructible_v<EditorLayer>);
static_assert(!std::is_copy_constructible_v<EditorLayer>);
