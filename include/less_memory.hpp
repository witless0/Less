#pragma once
#include "less_runtime.hpp"
#include <algorithm>
#include <new>

namespace less_rt {
template <class T, class... A> object_type_t<T> *memory_construct(void *storage, A &&...arguments) {
    using Object = object_type_t<T>;
    if (!storage)
        panic("cannot construct an object at null");
    if (reinterpret_cast<usize>(storage) % alignof(Object))
        panic("misaligned object construction");
    return std::construct_at(static_cast<Object *>(storage), std::forward<A>(arguments)...);
}
template <class T> void memory_destroy(object_type_t<T> *pointer, usize count = 1) {
    if (!pointer)
        return;
    if (reinterpret_cast<usize>(pointer) % alignof(object_type_t<T>))
        panic("misaligned object destruction");
    if (count > std::numeric_limits<usize>::max() / sizeof(object_type_t<T>))
        panic("object count overflow");
    for (usize i = count; i > 0; --i)
        std::destroy_at(pointer + i - 1);
}
} // namespace less_rt
