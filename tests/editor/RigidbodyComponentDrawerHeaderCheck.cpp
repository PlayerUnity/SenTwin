#include "editor/RigidbodyComponentDrawer.h"
#include <type_traits>
class RigidbodyComponent;
template<class T,class=void>struct is_complete_body:std::false_type{};
template<class T>struct is_complete_body<T,std::void_t<decltype(sizeof(T))>>:std::true_type{};
static_assert(!is_complete_body<RigidbodyComponent>::value);
namespace sentwin::physics { class PhysicsWorld; }
static_assert(!is_complete_body<sentwin::physics::PhysicsWorld>::value);
