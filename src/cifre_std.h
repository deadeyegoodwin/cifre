// Copyright 2026, David Goodwin. All rights reserved.
#pragma once

#include <array>
#include <cassert>
#include <tuple>

//
// Lightly customized versions of some std containers (array) that
// include error/bounds checking in debug mode. A more controllable
// alternative to defining _GLIBCXX_DEBUG or _GLIBCXX_ASSERTION across
// all compilation units.
//

//
// cifre::array
//
#ifndef NDEBUG

namespace cifre {

template <typename T, std::size_t N>
struct array : std::array<T, N> {
  constexpr T& operator[](std::size_t n) {
   assert(n < N);
   return std::array<T, N>::operator[](n);
 }
  constexpr const T& operator[](std::size_t n) const {
   assert(n < N);
   return std::array<T, N>::operator[](n);
 }
};

} // namespace cifre

// Enable std::tuple_size_v and structured bindings
namespace std {

template <typename T, size_t N>
struct tuple_size<cifre::array<T, N>> : integral_constant<size_t, N> {};

template <size_t I, typename T, size_t N>
struct tuple_element<I, cifre::array<T, N>> {
  using type = T;
};

} // std

#else  // !NDEBUG

namespace cifre {

template <typename T, std::size_t N>
using array = std::array<T, N>;

} // namespace cifre

#endif
