#include "editor/UIComponentDrawers.h"
#include <type_traits>
class EditorLayer;
class UIImageComponent;
namespace sentwin::rhi::vulkan {class GpuTexture;}
template<class T,class=void>struct ui_type_complete:std::false_type{};
template<class T>struct ui_type_complete<T,std::void_t<decltype(sizeof(T))>>:std::true_type{};
static_assert(!ui_type_complete<EditorLayer>::value);
static_assert(!ui_type_complete<UIImageComponent>::value);
static_assert(!ui_type_complete<sentwin::rhi::vulkan::GpuTexture>::value);
