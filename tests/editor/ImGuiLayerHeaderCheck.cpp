#include "editor/ImGuiLayer.h"
#include <type_traits>

static_assert(sizeof(ImGuiLayer) > 0);
static_assert(std::is_destructible_v<ImGuiLayer>);
static_assert(!std::is_copy_constructible_v<ImGuiLayer>);
static_assert(!std::is_move_constructible_v<ImGuiLayer>);
template<class T> concept CompleteType = requires { sizeof(T); };
static_assert(!CompleteType<EditorLayer>, "ImGuiLayer must not expose EditorLayer implementation");
