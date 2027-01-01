#pragma once

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <functional>
#include <memory>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>

#include "compact_int_array.h"
#include "pack_manipulation.h"

namespace misc {

/// @brief A fixed-size array of N variants -- roughly a
/// std::array<std::variant<Types...>, N>, but with the discriminants packed
/// into a compact_int_array rather than one per element.
///
/// Every slot always holds one of the alternatives; there is no valueless
/// state. A default-constructed array holds a value-initialised
/// alternative 0 in every slot.
/// @tparam N The number of slots
/// @tparam ...Types The alternatives a slot may hold
template <size_t N, typename... Types>
class array_of_variant {
  using TupleType = std::tuple<Types...>;

  template <size_t Alt>
  using alt_type_t = typename std::tuple_element<Alt, TupleType>::type;

  // Terminates the Alt recursions below. Every slot always holds a valid
  // alternative index, so this is unreachable -- but saying so explicitly
  // (rather than falling out of the recursion doing nothing) is what lets
  // the optimiser see that every slot really does get constructed. Without
  // it GCC reports the copy/move constructors as leaving storage
  // uninitialised.
  [[noreturn]] static void invalid_alternative() {
    assert(false && "array_of_variant: alternative index out of range");
    std::abort();
  }

 public:
  /// @brief The packed array of per-slot alternative indices. Sized for
  /// sizeof...(Types) - 1, the largest index an element can hold.
  using alternatives_type = compact_int_array<sizeof...(Types) - 1, N>;

 protected:
  alternatives_type alternatives{};

  std::aligned_storage_t<std::max({sizeof(Types)..., alignof(Types)...}),
                         std::max({alignof(Types)...})>
      storage[N]{};

  template <size_t Alt>
  void destroy_at(size_t alt, size_t pos) {
    if constexpr (Alt == sizeof...(Types)) {
      invalid_alternative();
    } else if (Alt == alt) {
      auto* ptr = reinterpret_cast<alt_type_t<Alt>*>(&storage[pos]);
      std::destroy_at(ptr);
    } else {
      destroy_at<Alt + 1>(alt, pos);
    }
  }

  void destroy_at(size_t pos) { destroy_at<0>(alternatives.get(pos), pos); }

  void clear() {
    for (size_t i = 0; i < size(); ++i) {
      destroy_at(i);
    }
  }

  template <size_t Alt, typename Array>
  void copy_element_to_empty_arr(Array&& o, size_t pos) {
    if constexpr (Alt == sizeof...(Types)) {
      invalid_alternative();
    } else if (Alt == o.alternatives.get(pos)) {
      using alt_type = alt_type_t<Alt>;
      if constexpr (std::is_rvalue_reference_v<decltype(o)>) {
        new (&storage[pos])
            alt_type(std::move(reinterpret_cast<alt_type&>(o.storage[pos])));
      } else {
        new (&storage[pos])
            alt_type(reinterpret_cast<const alt_type&>(o.storage[pos]));
      }
    } else {
      copy_element_to_empty_arr<Alt + 1>(std::forward<Array>(o), pos);
    }
  }

  template <typename Array>
  void copy_element_to_empty_arr(Array&& o, size_t pos) {
    copy_element_to_empty_arr<0>(std::forward<Array>(o), pos);
  }

  // Builds every slot of this array from o's, in storage that currently
  // holds no objects at all. If a constructor throws, the slots built so far
  // are destroyed again -- leaving the storage holding no objects, as it
  // started -- and the exception propagates.
  template <typename Array>
  void copy_to_raw_storage(Array&& o) {
    size_t i = 0;
    try {
      for (; i < size(); ++i) {
        copy_element_to_empty_arr(std::forward<Array>(o), i);
        alternatives.set(i, o.alternatives.get(i));
      }
    } catch (...) {
      for (size_t j = 0; j < i; ++j) destroy_at(j);
      throw;
    }
  }

  // Puts a value-initialised alternative 0 into slot pos, whose storage
  // must hold no object. This is how a slot is kept from being valueless
  // when building another value in it throws. If alternative 0's own
  // value-initialisation throws there is nothing left to fall back to, so
  // that terminates -- as it does if alternative 0 cannot be
  // value-initialised at all.
  void restore_default(size_t pos) noexcept {
    if constexpr (std::is_default_constructible_v<alt_type_t<0>>) {
      new (&storage[pos]) alt_type_t<0>{};
      alternatives.set(pos, 0);
    } else {
      (void)pos;
      std::terminate();
    }
  }

  // Assignment helper: clears this array, then builds it from o. If that
  // throws, every slot is reset to a value-initialised alternative 0.
  template <typename Array>
  void assign_from(Array&& o) {
    clear();
    try {
      copy_to_raw_storage(std::forward<Array>(o));
    } catch (...) {
      for (size_t i = 0; i < size(); ++i) restore_default(i);
      throw;
    }
  }

  // Fills every slot, in storage holding no objects, with a
  // value-initialised alternative 0. If one throws, those already built are
  // destroyed again and the exception propagates.
  void construct_defaults() {
    size_t i = 0;
    try {
      for (; i < N; ++i) {
        new (&storage[i]) alt_type_t<0>{};
        alternatives.set(i, 0);
      }
    } catch (...) {
      for (size_t j = 0; j < i; ++j) destroy_at(j);
      throw;
    }
  }

  [[nodiscard]] bool points_into_storage(const void* p) const {
    const auto* const b = reinterpret_cast<const unsigned char*>(storage);
    const auto* const e = reinterpret_cast<const unsigned char*>(storage + N);
    const auto* const q = static_cast<const unsigned char*>(p);
    return !std::less<const unsigned char*>{}(q, b) &&
           std::less<const unsigned char*>{}(q, e);
  }

  template <size_t Alt, typename T>
  void fill_from(const T& t) {
    for (size_t i = 0; i < size(); ++i) {
      emplace<Alt>(i, t);
    }
  }

  template <size_t Alt>
  static bool cmp_element(size_t alt, const void* lhs, const void* rhs) {
    if constexpr (Alt == sizeof...(Types)) {
      invalid_alternative();
    } else if (Alt == alt) {
      using alt_type = alt_type_t<Alt>;
      return *reinterpret_cast<const alt_type*>(lhs) ==
             *reinterpret_cast<const alt_type*>(rhs);
    } else {
      return cmp_element<Alt + 1>(alt, lhs, rhs);
    }
  }

  template <size_t Alt, typename Func>
  void visit(Func& func, size_t pos, size_t alt) {
    if constexpr (Alt == sizeof...(Types)) {
      invalid_alternative();
    } else if (Alt == alt) {
      using alt_type = alt_type_t<Alt>;
      func(pos, reinterpret_cast<alt_type&>(storage[pos]));
    } else {
      return visit<Alt + 1>(func, pos, alt);
    }
  }

  template <size_t Alt, typename Func>
  void visit(Func& func, size_t pos, size_t alt) const {
    if constexpr (Alt == sizeof...(Types)) {
      invalid_alternative();
    } else if (Alt == alt) {
      using alt_type = alt_type_t<Alt>;
      func(pos, reinterpret_cast<const alt_type&>(storage[pos]));
    } else {
      return visit<Alt + 1>(func, pos, alt);
    }
  }

 public:
  /// @brief Constructs an array holding a value-initialised alternative 0
  /// in every slot
  array_of_variant() noexcept(
      std::is_nothrow_default_constructible_v<alt_type_t<0>>) {
    construct_defaults();
  }

  /// @brief Copies every slot of @p o, alternative and value alike
  /// @param o The array to copy
  array_of_variant(const array_of_variant& o) noexcept(
      (std::is_nothrow_copy_constructible_v<Types> && ...)) {
    copy_to_raw_storage(o);
  }

  /// @brief Moves every slot of @p o
  /// @param o The array to move from. Its slots keep their alternatives and
  /// hold moved-from values.
  array_of_variant(array_of_variant&& o) noexcept(
      (std::is_nothrow_move_constructible_v<Types> && ...)) {
    copy_to_raw_storage(std::move(o));
  }

  /// @brief Replaces the contents with a copy of @p o
  /// @param o The array to copy
  /// @return *this
  /// @note If copying a value throws, every slot is left holding a
  /// value-initialised alternative 0.
  array_of_variant& operator=(const array_of_variant& o) noexcept(
      (std::is_nothrow_copy_constructible_v<Types> && ...)) {
    if (&o != this) assign_from(o);
    return *this;
  }

  /// @brief Replaces the contents with the values moved out of @p o
  /// @param o The array to move from
  /// @return *this
  /// @note If moving a value throws, every slot is left holding a
  /// value-initialised alternative 0.
  array_of_variant& operator=(array_of_variant&& o) noexcept(
      (std::is_nothrow_move_constructible_v<Types> && ...)) {
    if (&o != this) assign_from(std::move(o));
    return *this;
  }

  /// @brief Destroys the active alternative of every slot
  ~array_of_variant() { clear(); }

  /// @brief Exchanges contents with @p o
  /// @param o The array to exchange with
  /// @note If a move throws, both arrays stay valid, with nothing leaked,
  /// but their contents may be partly exchanged.
  /// @note The elements are moved rather than the raw storage bytes being
  /// exchanged, since the alternatives need not be trivially relocatable.
  void swap(array_of_variant& o) noexcept(
      (std::is_nothrow_move_constructible_v<Types> && ...)) {
    array_of_variant tmp(std::move(*this));
    *this = std::move(o);
    o = std::move(tmp);
  }

  /// @brief Exchanges the contents of @p lhs and @p rhs
  /// @param lhs The first array
  /// @param rhs The second array
  friend void swap(array_of_variant& lhs, array_of_variant& rhs) noexcept(
      (std::is_nothrow_move_constructible_v<Types> && ...)) {
    lhs.swap(rhs);
  }

  /// @brief Compares the active alternative and value of every slot
  /// @param lhs The first array
  /// @param rhs The second array
  /// @return true if each slot holds the same alternative and those values
  /// compare equal
  [[nodiscard]] friend bool operator==(const array_of_variant& lhs,
                                       const array_of_variant& rhs) {
    if (lhs.alternatives != rhs.alternatives) {
      return false;
    }

    for (size_t i = 0; i < lhs.size(); ++i) {
      if (!cmp_element<0>(lhs.alternatives.get(i), lhs.storage + i,
                          rhs.storage + i))
        return false;
    }
    return true;
  }

  /// @copydoc operator==()
  [[nodiscard]] friend bool operator!=(const array_of_variant& lhs,
                                       const array_of_variant& rhs) {
    return !(lhs == rhs);
  }

  /// @brief Returns the slot's value, which must be of alternative @p Type
  /// @tparam Type The expected alternative. It must appear exactly once in
  /// Types.
  /// @param pos The slot index. It must be less than N.
  /// @return A reference to the value
  /// @throws std::bad_variant_access if the slot holds another alternative
  template <typename Type>
  [[nodiscard]] alt_type_t<index_of_v<Type, Types...>>& get(size_t pos) {
    return get<index_of_v<Type, Types...>>(pos);
  }

  /// @copydoc get(size_t)
  template <typename Type>
  [[nodiscard]] const alt_type_t<index_of_v<Type, Types...>>& get(
      size_t pos) const {
    return get<index_of_v<Type, Types...>>(pos);
  }

  /// @brief Returns the slot's value, which must be of alternative @p Alt
  /// @tparam Alt The expected alternative index
  /// @param pos The slot index. It must be less than N.
  /// @return A reference to the value
  /// @throws std::bad_variant_access if the slot holds another alternative
  template <size_t Alt>
  [[nodiscard]] alt_type_t<Alt>& get(size_t pos) {
    auto* ptr = get_if<Alt>(pos);
    if (ptr == nullptr) throw std::bad_variant_access();
    return *ptr;
  }

  /// @copydoc get(size_t)
  template <size_t Alt>
  [[nodiscard]] const alt_type_t<Alt>& get(size_t pos) const {
    auto* ptr = get_if<Alt>(pos);
    if (ptr == nullptr) throw std::bad_variant_access();
    return *ptr;
  }

  /// @brief Returns the slot's value if it holds alternative @p Type
  /// @tparam Type The expected alternative. It must appear exactly once in
  /// Types.
  /// @param pos The slot index. It must be less than N.
  /// @return A pointer to the value, or nullptr if the slot holds another
  /// alternative
  template <typename Type>
  [[nodiscard]] alt_type_t<index_of_v<Type, Types...>>* get_if(size_t pos) {
    return get_if<index_of_v<Type, Types...>>(pos);
  }

  /// @copydoc get_if(size_t)
  template <typename Type>
  [[nodiscard]] alt_type_t<index_of_v<Type, Types...>> const* get_if(
      size_t pos) const {
    return get_if<index_of_v<Type, Types...>>(pos);
  }

  /// @brief Returns the slot's value if it holds alternative @p Alt
  /// @tparam Alt The expected alternative index
  /// @param pos The slot index. It must be less than N.
  /// @return A pointer to the value, or nullptr if the slot holds another
  /// alternative
  template <size_t Alt>
  [[nodiscard]] alt_type_t<Alt> const* get_if(size_t pos) const {
    if (alternatives.get(pos) != Alt) return nullptr;
    return reinterpret_cast<const alt_type_t<Alt>*>(&storage[pos]);
  }

  /// @copydoc get_if(size_t)
  template <size_t Alt>
  [[nodiscard]] alt_type_t<Alt>* get_if(size_t pos) {
    if (alternatives.get(pos) != Alt) return nullptr;
    return reinterpret_cast<alt_type_t<Alt>*>(&storage[pos]);
  }

  /// @brief Replaces the slot's value with a @p Type constructed in place,
  /// destroying whatever alternative was there
  /// @tparam Type The alternative to construct. It must appear exactly once
  /// in Types.
  /// @tparam ...Args The constructor argument types
  /// @param pos The slot index. It must be less than N.
  /// @param ...args The arguments forwarded to the alternative's constructor
  /// @return A reference to the new value
  template <typename Type, typename... Args>
  alt_type_t<index_of_v<Type, Types...>>& emplace(size_t pos, Args&&... args) {
    return emplace<index_of_v<Type, Types...>>(pos,
                                               std::forward<Args>(args)...);
  }

  /// @brief Replaces the slot's value with alternative @p Alt constructed
  /// in place, destroying whatever alternative was there
  /// @tparam Alt The alternative index to construct
  /// @tparam ...Args The constructor argument types
  /// @param pos The slot index. It must be less than N.
  /// @param ...args The arguments forwarded to the alternative's constructor
  /// @return A reference to the new value
  /// @note If the constructor throws, the slot is left holding a
  /// value-initialised alternative 0 rather than no value at all.
  template <size_t Alt, typename... Args>
  alt_type_t<Alt>& emplace(size_t pos, Args&&... args) {
    destroy_at(pos);
    try {
      auto* const ptr =
          new (&storage[pos]) alt_type_t<Alt>(std::forward<Args>(args)...);
      // Only record the alternative once its value exists.
      alternatives.set(pos, Alt);
      return *ptr;
    } catch (...) {
      restore_default(pos);
      throw;
    }
  }

  /// @brief Sets every slot to a @p Type constructed from @p t
  /// @tparam Type The alternative to construct. It must appear exactly once
  /// in Types.
  /// @tparam T The argument type
  /// @param t The value each slot's alternative is constructed from
  template <typename Type, typename T>
  void fill(const T& t) {
    fill<index_of_v<Type, Types...>>(t);
  }

  /// @brief Sets every slot to alternative @p Alt constructed from @p t
  /// @tparam Alt The alternative index to construct
  /// @tparam T The argument type
  /// @param t The value each slot's alternative is constructed from. It may
  /// be one of this array's own values.
  template <size_t Alt, typename T>
  void fill(const T& t) {
    // emplace() destroys a slot before rebuilding it, so if t lives in this
    // array, work from a copy of it.
    if (points_into_storage(std::addressof(t))) {
      const T value(t);
      fill_from<Alt>(value);
    } else {
      fill_from<Alt>(t);
    }
  }

  /// @brief Returns the number of slots
  /// @return N
  [[nodiscard]] constexpr size_t size() const { return N; }

  /// @brief Calls @p func for every slot with its active alternative
  /// @tparam Func The visitor type. It must be callable as
  /// func(size_t, Alt&) for every alternative.
  /// @param func The visitor, passed each slot's index and value
  template <typename Func>
  void visit(Func&& func) {
    for (size_t i = 0; i < size(); ++i) {
      visit(i, func);
    }
  }

  /// @copydoc visit(Func&&)
  template <typename Func>
  void visit(Func&& func) const {
    for (size_t i = 0; i < size(); ++i) {
      visit(i, func);
    }
  }

  /// @brief Calls @p func for each slot currently holding alternative @p Alt
  /// @tparam Alt The alternative index to visit
  /// @tparam Func The visitor type, callable as func(size_t, Alt&)
  /// @param func The visitor, passed each matching slot's index and value
  template <size_t Alt, typename Func>
  void visit_alternative(Func&& func) {
    for (size_t i = 0; i < size(); ++i) {
      if (alternatives.get(i) == Alt)
        func(i, reinterpret_cast<alt_type_t<Alt>&>(storage[i]));
    }
  }

  /// @copydoc visit_alternative(Func&&)
  template <size_t Alt, typename Func>
  void visit_alternative(Func&& func) const {
    for (size_t i = 0; i < size(); ++i) {
      if (alternatives.get(i) == Alt)
        func(i, reinterpret_cast<const alt_type_t<Alt>&>(storage[i]));
    }
  }

  /// @brief Calls @p func for each slot currently holding a @p Type
  /// @tparam Type The alternative to visit. It must appear exactly once in
  /// Types.
  /// @tparam Func The visitor type, callable as func(size_t, Type&)
  /// @param func The visitor, passed each matching slot's index and value
  template <typename Type, typename Func>
  void visit_alternative(Func&& func) {
    visit_alternative<index_of_v<Type, Types...>>(std::forward<Func>(func));
  }

  /// @copydoc visit_alternative(Func&&)
  template <typename Type, typename Func>
  void visit_alternative(Func&& func) const {
    visit_alternative<index_of_v<Type, Types...>>(std::forward<Func>(func));
  }

  /// @brief Calls @p func with the active alternative of one slot
  /// @tparam Func The visitor type. It must be callable as
  /// func(size_t, Alt&) for every alternative.
  /// @param pos The slot index. It must be less than N.
  /// @param func The visitor, passed the slot's index and value
  template <typename Func>
  void visit(size_t pos, Func&& func) {
    visit<0>(func, pos, alternatives.get(pos));
  }

  /// @copydoc visit(size_t, Func&&)
  template <typename Func>
  void visit(size_t pos, Func&& func) const {
    visit<0>(func, pos, alternatives.get(pos));
  }
};

}  // namespace misc
