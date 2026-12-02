#include "editor/ColliderComponentDrawer.h"
#include <type_traits>
class ColliderComponent;
template<class T,class=void>struct is_complete_collider:std::false_type{};
template<class T>struct is_complete_collider<T,std::void_t<decltype(sizeof(T))>>:std::true_type{};
static_assert(!is_complete_collider<ColliderComponent>::value);
namespace sentwin::physics { class PhysicsWorld; }
static_assert(!is_complete_collider<sentwin::physics::PhysicsWorld>::value);
