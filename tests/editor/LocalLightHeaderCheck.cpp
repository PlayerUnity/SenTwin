#include "scene/PointLightComponent.h"
#include "scene/SpotLightComponent.h"
#include "scene/LocalLightSerialization.h"
#include "editor/LocalLightComponentDrawer.h"
#include <type_traits>

static_assert(std::is_base_of_v<Component, sentwin::scene::PointLightComponent>);
static_assert(std::is_base_of_v<Component, sentwin::scene::SpotLightComponent>);
