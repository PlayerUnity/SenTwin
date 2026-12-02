#include "editor/AssetInspectorPanel.h"
#include <type_traits>
class EditorLayer;
class Scene;
namespace sentwin::editor::preview { class AssetPreviewService; }
template<class T,class=void>struct asset_type_complete:std::false_type{};
template<class T>struct asset_type_complete<T,std::void_t<decltype(sizeof(T))>>:std::true_type{};
static_assert(!asset_type_complete<EditorLayer>::value);
static_assert(!asset_type_complete<Scene>::value);
static_assert(!asset_type_complete<sentwin::editor::preview::AssetPreviewService>::value);
