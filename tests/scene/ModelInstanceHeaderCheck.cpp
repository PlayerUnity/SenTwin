#include "../../src/scene/ModelInstance.h"
#ifdef VK_VERSION_1_0
#error ModelInstance public header must not include Vulkan
#endif
#include <type_traits>
static_assert(std::is_same_v<decltype(ModelInstanceMeshBinding::metadata),
    std::shared_ptr<const sentwin::assets::MeshRenderMetadata>>);
