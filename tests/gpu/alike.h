// Compares functions as declared in src/ with those of the real headers.
#pragma once
#include <type_traits>

template <class A, class B> constexpr bool alike() {
    if constexpr (std::is_void_v<A> || std::is_void_v<B>) return std::is_void_v<A> && std::is_void_v<B>;
    else return sizeof(A) == sizeof(B) && std::is_floating_point_v<A> == std::is_floating_point_v<B>;
}
template <class R, class... A, class S, class... B> constexpr bool same_function(R (*)(A...), S (*)(B...)) {
    if constexpr (sizeof...(A) == sizeof...(B)) return alike<R, S>() && (alike<A, B>() && ...);
    else return false;
}
#define CHECK_FUNCTION(ours, real) static_assert(same_function(decltype(ours)(nullptr), real(nullptr)))
