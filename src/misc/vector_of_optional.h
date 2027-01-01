#pragma once

#include <algorithm>
#include <cassert>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <memory>
#include <new>
#include <optional>
#include <type_traits>
#include <utility>

#include "allocated_storages.h"
#include "compact_int_array.h"

namespace misc {

/// @brief A growable sequence of slots, each of which either holds a T or
/// is empty -- roughly a std::vector<std::optional<T>>, but with the "is
/// set" flags packed into a bitmap that shares a single allocation with the
/// elements rather than one flag per element.
///
/// Exception safety follows std::vector. If an operation throws, the vector
/// is always left valid, with nothing leaked. Appending (emplace_back,
/// push_back), reserve(), copy assignment, and inserting when that
/// reallocates, all leave the vector unchanged if they throw -- values are
/// moved to a new allocation only when their move can't throw, and are
/// copied otherwise. Shifting values in place (emplace() without
/// reallocating, erase()) can only promise that the vector stays valid if
/// a move throws.
/// @tparam T The element type
template <typename T>
class vector_of_optional {
 protected:
  size_t curr_size = 0;
  allocated_storages<uint8_t, T> storages;

  static constexpr size_t BITS_STORE_IND = 0;
  static constexpr size_t DATA_STORE_IND = 1;
  static allocated_storages<uint8_t, T> make_storages(size_t capacity) {
    allocated_storages<uint8_t, T> storages{
        (capacity + CHAR_BIT - 1) / CHAR_BIT, capacity};
    const auto& bits_range = storages.template get<BITS_STORE_IND>();
    std::fill(bits_range.begin(), bits_range.end(), 0x00);
    return storages;
  }

  T* data() {
    return reinterpret_cast<T*>(
        storages.template get<DATA_STORE_IND>().begin());
  }

  static bool is_bit_set(size_t i, const arr_range<uint8_t>& octs) {
    return misc::get_bit(octs.begin(), i);
  }

  bool is_set(size_t i) const {
    const auto& range = storages.template get<BITS_STORE_IND>();
    assert(i < range.size() * sizeof(uint8_t) * CHAR_BIT);
    return misc::get_bit(range.begin(), i);
  }

  void set_bit(size_t i) {
    const auto& range = storages.template get<BITS_STORE_IND>();
    assert(i < range.size() * sizeof(uint8_t) * CHAR_BIT);
    misc::set_bit(range.begin(), true, i);
  }

  void reset_bit(size_t i) {
    const auto& range = storages.template get<BITS_STORE_IND>();
    assert(i < range.size() * sizeof(uint8_t) * CHAR_BIT);
    misc::set_bit(range.begin(), false, i);
  }

  // The capacity to grow to when at least s slots are needed: at least
  // double the current one, so that a run of insertions reallocates only
  // O(log n) times.
  [[nodiscard]] size_t grown_capacity(size_t s) const {
    return std::max(s, 2 * capacity());
  }

  static constexpr size_t no_gap = static_cast<size_t>(-1);

  template <typename... Args>
  static constexpr bool is_nullopt_v =
      sizeof...(Args) == 1 &&
      (std::is_same_v<std::remove_cv_t<std::remove_reference_t<Args>>,
                      std::nullopt_t> && ...);

  // Moves every engaged slot of the current storage into `to`, which must
  // hold no values, at the same index -- or one further along for slots at
  // or after `gap`, leaving a hole there.
  //
  // Like std::vector, this moves only if T's move constructor cannot throw
  // (or T cannot be copied), and copies otherwise. So if a constructor
  // throws, the current storage still holds every value intact: everything
  // already built in `to` (including anything the caller had built there)
  // is destroyed again and the exception propagates.
  void move_elements_into(allocated_storages<uint8_t, T>& to,
                          size_t gap = no_gap) {
    auto from_data = storages.template get<DATA_STORE_IND>();
    auto from_bits = storages.template get<BITS_STORE_IND>();
    auto to_data = to.template get<DATA_STORE_IND>();
    auto to_bits = to.template get<BITS_STORE_IND>();
    try {
      for (size_t i = 0; i < from_data.size(); ++i) {
        if (!is_bit_set(i, from_bits)) continue;
        const size_t to_pos = i + (i >= gap ? size_t{1} : size_t{0});
        if (to_pos >= to_data.size()) continue;
        new (to_data.begin() + to_pos) T(std::move_if_noexcept(from_data[i]));
        misc::set_bit(to_bits.begin(), true, to_pos);
      }
    } catch (...) {
      destroy_arr_elements(to);
      throw;
    }
  }

  // Swaps in `to` as the storage and destroys what is left in the old one.
  void adopt_storages(allocated_storages<uint8_t, T>& to) noexcept {
    using std::swap;
    swap(storages, to);
    destroy_arr_elements(to);
  }

  void maybe_reallocate_and_copy_exact(size_t s) {
    auto tmp_storages = make_storages(s);
    move_elements_into(tmp_storages);
    adopt_storages(tmp_storages);
  }

  void maybe_reallocate_and_copy(size_t s) {
    if (capacity() >= s) return;
    maybe_reallocate_and_copy_exact(grown_capacity(s));
  }

  static void destroy_arr_elements(allocated_storages<uint8_t, T>& storages) {
    const auto& data_range = storages.template get<DATA_STORE_IND>();
    const auto& bits_range = storages.template get<BITS_STORE_IND>();
    for (size_t i = 0; i < data_range.size(); ++i) {
      if (is_bit_set(i, bits_range)) {
        std::destroy_at(data_range.begin() + i);
        misc::set_bit(bits_range.begin(), false, i);
      }
    }
  }

  // Builds a value in slot pos of `to`, which must be empty, and marks it.
  template <typename... Args>
  static T* construct_in(allocated_storages<uint8_t, T>& to, size_t pos,
                         Args&&... args) {
    T* const ptr = new (to.template get<DATA_STORE_IND>().begin() + pos)
        T(std::forward<Args>(args)...);
    misc::set_bit(to.template get<BITS_STORE_IND>().begin(), true, pos);
    return ptr;
  }

  // std::less gives a total order even over unrelated pointers, where the
  // built-in < does not.
  [[nodiscard]] bool points_into_storage(const T* p) {
    return !std::less<const T*>{}(p, data()) &&
           std::less<const T*>{}(p, data() + capacity());
  }

  // Moves the values in [pos, size()) one slot along, leaving slot pos
  // empty. There must be room for one more slot.
  //
  // If a move throws, the vector stays valid -- every value is destroyed
  // exactly once, by the destructor at the latest -- but the slots from pos
  // on may have been partly shifted, as with std::vector::insert for a type
  // whose move can throw.
  void shift_up_from(size_t pos) {
    for (size_t i = size(); i > pos; --i) {
      if (is_set(i - 1)) {
        emplace_at(i, std::move(*(data() + i - 1)));
        reset(i - 1);
      } else {
        reset(i);
      }
    }
  }

  void fill_from(const T& t) {
    for (size_t i = 0; i < size(); ++i) {
      emplace_at(i, t);
    }
  }

 public:
  /// @brief Iterates over every slot of the vector, engaged or not.
  ///
  /// Dereferencing yields a `const T*` that is null for a slot that holds no
  /// value, in the same spirit as `vector_of_optional::operator[]`, so
  /// reaching a member reads `(*it)->member`.
  ///
  /// @note There is deliberately no `operator->`. The standard requires
  /// `it->m` to mean `(*it).m`; here `*it` is itself a pointer, so an
  /// `operator->` could only mean `(*it)->m` -- quietly one level of
  /// indirection off, and skipping the null check that `*it` invites.
  struct const_iterator {
    using iterator_category = std::random_access_iterator_tag;
    using difference_type = std::ptrdiff_t;
    using value_type = const T*;

    /// @brief Present so that std::iterator_traits is complete, which the
    /// standard helpers (std::next, std::prev, std::reverse_iterator) need.
    /// There is no operator->; @c operator* already yields this type.
    using pointer = const T*;

    using reference = const T*;

    /// @brief Constructs an iterator onto one slot
    /// @param index The slot index
    /// @param v The container iterated over. It must outlive the iterator.
    const_iterator(size_t index, const vector_of_optional& v)
        : ind(index), arr(&v) {}

    /// @brief Constructs a singular iterator, which may only be assigned to
    const_iterator() = default;

    /// @brief Returns a handle to the current slot's value
    /// @return A pointer to the value, or nullptr if the slot is empty
    reference operator*() const { return (*arr)[ind]; }

    /// @brief Returns a handle to the slot @p diff positions away
    /// @param diff The offset from this iterator
    /// @return A pointer to the value, or nullptr if that slot is empty
    reference operator[](difference_type diff) const { return *(*this + diff); }

    /// @brief Returns the iterator @p diff positions forward
    /// @param diff How far to advance
    /// @return The advanced iterator
    const_iterator operator+(difference_type diff) const {
      auto retval = *this;
      retval += diff;
      return retval;
    }

    /// @brief Advances to the next slot, engaged or not
    /// @return *this
    const_iterator& operator++() {
      ++ind;
      return *this;
    }

    /// @brief Advances to the next slot, engaged or not
    /// @return The iterator's value from before the increment
    const_iterator operator++(int) {
      auto retval = *this;
      ++*this;
      return retval;
    }

    /// @brief Returns the iterator @p diff positions back
    /// @param diff How far to retreat
    /// @return The retreated iterator
    const_iterator operator-(difference_type diff) const {
      auto retval = *this;
      retval -= diff;
      return retval;
    }

    /// @brief Steps back to the previous slot, engaged or not
    /// @return *this
    const_iterator& operator--() {
      --ind;
      return *this;
    }

    /// @brief Steps back to the previous slot, engaged or not
    /// @return The iterator's value from before the decrement
    const_iterator operator--(int) {
      auto retval = *this;
      --*this;
      return retval;
    }

    /// @brief Advances this iterator by @p diff positions
    /// @param diff How far to advance
    /// @return *this
    const_iterator& operator+=(difference_type diff) {
      ind = static_cast<size_t>(static_cast<difference_type>(ind) + diff);
      return *this;
    }

    /// @brief Moves this iterator back by @p diff positions
    /// @param diff How far to retreat
    /// @return *this
    const_iterator& operator-=(difference_type diff) {
      return (*this += -diff);
    }

    /// @brief Returns the iterator @p lhs positions forward of @p rhs
    /// @param lhs How far to advance
    /// @param rhs The iterator to advance
    /// @return The advanced iterator
    friend const_iterator operator+(difference_type lhs,
                                    const const_iterator& rhs) {
      return rhs + lhs;
    };

    /// @brief Returns the distance between two iterators
    /// @param lhs The iterator to measure from
    /// @param rhs The iterator to measure to
    /// @return How many positions @p rhs is behind @p lhs
    friend difference_type operator-(const const_iterator& lhs,
                                     const const_iterator& rhs) {
      return static_cast<difference_type>(lhs.ind) -
             static_cast<difference_type>(rhs.ind);
    };

    /// @brief Compares position and container identity
    /// @param lhs The first iterator
    /// @param rhs The second iterator
    /// @return true if both refer to the same slot of the same container
    friend bool operator==(const const_iterator& lhs,
                           const const_iterator& rhs) {
      return lhs.ind == rhs.ind && lhs.arr == rhs.arr;
    };

    /// @copydoc operator==()
    friend bool operator!=(const const_iterator& lhs,
                           const const_iterator& rhs) {
      return !(lhs == rhs);
    };

    /// @brief Orders two iterators into the same container by position
    /// @param lhs The first iterator
    /// @param rhs The second iterator
    /// @return true if @p lhs refers to an earlier slot than @p rhs
    friend bool operator<(const const_iterator& lhs,
                          const const_iterator& rhs) {
      return lhs.ind < rhs.ind;
    }
    /// @copydoc operator<()
    friend bool operator>(const const_iterator& lhs,
                          const const_iterator& rhs) {
      return rhs < lhs;
    }
    /// @copydoc operator<()
    friend bool operator<=(const const_iterator& lhs,
                           const const_iterator& rhs) {
      return !(rhs < lhs);
    }
    /// @copydoc operator<()
    friend bool operator>=(const const_iterator& lhs,
                           const const_iterator& rhs) {
      return !(lhs < rhs);
    }

   private:
    size_t ind = 0;
    // A pointer rather than a reference, so that iterators can be assigned.
    const vector_of_optional* arr = nullptr;
  };

  /// @brief Constructs an empty vector with no allocation
  vector_of_optional() noexcept : curr_size{0}, storages{make_storages(0)} {}

  /// @brief Copies the size and contents of @p o, engaged slots and all
  /// @param o The vector to copy
  vector_of_optional(const vector_of_optional& o)
      : storages{make_storages(o.size())} {
    curr_size = o.size();
    try {
      for (size_t i = 0; i < o.size(); ++i) {
        if (const auto* v = o[i]) {
          emplace_at(i, *v);
        }
      }
    } catch (...) {
      // The destructor won't run for a constructor that throws.
      destroy_arr_elements(storages);
      throw;
    }
  }

  /// @brief Takes over the storage of @p o
  /// @param o The vector to move from. It is left empty.
  vector_of_optional(vector_of_optional&& o) noexcept
      : storages{make_storages(0)} {
    swap(o);
  }

  /// @brief Replaces the contents with a copy of @p o
  /// @param o The vector to copy
  /// @return *this
  vector_of_optional& operator=(const vector_of_optional& o) {
    if (&o != this) {
      vector_of_optional tmp(o);
      swap(tmp);
    }
    return *this;
  }

  /// @brief Replaces the contents with the storage taken from @p o
  /// @param o The vector to move from. It is left empty.
  /// @return *this
  vector_of_optional& operator=(vector_of_optional&& o) noexcept {
    if (&o != this) {
      swap(o);
      o.clear();
    }
    return *this;
  }

  /// @brief Destroys every engaged slot and releases the storage
  ~vector_of_optional() { destroy_arr_elements(storages); };

  /// @brief Exchanges contents with @p o
  /// @param o The vector to exchange with
  void swap(vector_of_optional& o) noexcept {
    using std::swap;
    swap(o.storages, storages);
    swap(o.curr_size, curr_size);
  }

  /// @brief Compares size, which slots are engaged, and the values held
  /// @param lhs The first vector
  /// @param rhs The second vector
  /// @return true if both have the same size and hold equal values in the
  /// same slots
  /// @note Capacity plays no part in the comparison.
  [[nodiscard]] friend bool operator==(const vector_of_optional& lhs,
                                       const vector_of_optional& rhs) {
    if (lhs.size() != rhs.size()) return false;

    for (size_t i = 0; i < lhs.size(); ++i) {
      const auto* l_ptr = lhs[i];
      const auto* r_ptr = rhs[i];
      if ((l_ptr == nullptr) != (r_ptr == nullptr)) return false;
      if (l_ptr != nullptr && !(*l_ptr == *r_ptr)) return false;
    }
    return true;
  }

  /// @copydoc operator==()
  [[nodiscard]] friend bool operator!=(const vector_of_optional& lhs,
                                       const vector_of_optional& rhs) {
    return !(lhs == rhs);
  }

  /// @brief Returns a handle to the value at @p pos
  /// @param pos The slot index. It must be less than size().
  /// @return A pointer to the value, or nullptr if the slot is empty
  [[nodiscard]] T* operator[](size_t pos) {
    return is_set(pos) ? data() + pos : nullptr;
  }

  /// @copydoc operator[](size_t)
  [[nodiscard]] const T* operator[](size_t pos) const {
    return const_cast<vector_of_optional*>(this)->operator[](pos);
  }

  /// @brief Appends a copy of @p arg as a new engaged slot
  /// @param arg The value to append
  /// @return A pointer to the appended value
  T* push_back(const T& arg) { return emplace_back(arg); }

  /// @brief Appends @p arg as a new engaged slot
  /// @param arg The value to move in
  /// @return A pointer to the appended value
  T* push_back(T&& arg) { return emplace_back(std::move(arg)); }

  /// @brief Appends a value constructed in place as a new engaged slot
  /// @tparam ...Args The constructor argument types
  /// @param ...args The arguments forwarded to T's constructor. They may
  /// refer to this vector's own elements.
  /// @return A pointer to the new value
  /// @note If the constructor throws, the vector is unchanged.
  template <typename... Args>
  T* emplace_back(Args&&... args) {
    if constexpr (is_nullopt_v<Args...>) {
      // An empty slot: nothing to construct.
      maybe_reallocate_and_copy(size() + 1);
      reset(size());
      ++curr_size;
      return nullptr;
    } else if (size() < capacity()) {
      T* const ptr = emplace_at(size(), std::forward<Args>(args)...);
      ++curr_size;
      return ptr;
    } else {
      // Build the new value in the new storage *before* moving the old
      // values out of the current one: args may refer to one of them.
      auto tmp_storages = make_storages(grown_capacity(size() + 1));
      T* const ptr =
          construct_in(tmp_storages, size(), std::forward<Args>(args)...);
      move_elements_into(tmp_storages);
      adopt_storages(tmp_storages);
      ++curr_size;
      return ptr;
    }
  }

  /// @brief Replaces the slot at @p pos with a value constructed in place
  /// @tparam ...Args The constructor argument types
  /// @param pos The slot index. It must be less than capacity().
  /// @param ...args The arguments forwarded to T's constructor
  /// @return A pointer to the new value
  /// @note This overwrites a slot; it does not shift anything, and it does
  /// not change size(). If the constructor throws, the slot is left empty.
  template <typename... Args>
  T* emplace_at(size_t pos, Args&&... args) {
    reset(pos);
    T* const ptr = new (data() + pos) T(std::forward<Args>(args)...);
    // Only mark the slot once the value exists.
    set_bit(pos);
    return ptr;
  }

  /// @brief Empties the slot at @p pos, destroying any value it held
  /// @param pos The slot index. It must be less than capacity().
  /// @return nullptr
  T* emplace_at(size_t pos, std::nullopt_t) {
    reset(pos);
    return nullptr;
  }

  /// @brief Inserts a value constructed in place at @p pos, shifting the
  /// slots at and after @p pos one position along
  /// @tparam ...Args The constructor argument types
  /// @param pos The index to insert at. It must not exceed size().
  /// @param ...args The arguments forwarded to T's constructor
  /// @return A pointer to the new value, or nullptr if @p args is
  /// std::nullopt, which inserts an empty slot
  /// @note If this reallocates and a constructor throws, the vector is
  /// unchanged. Without reallocating, a move that throws while shifting
  /// leaves the vector valid but with the later slots possibly disturbed.
  template <typename... Args>
  T* emplace(size_t pos, Args&&... args) {
    const auto s = size();
    if (s == pos) return emplace_back(std::forward<Args>(args)...);

    if constexpr (is_nullopt_v<Args...>) {
      // Inserting an empty slot.
      if (s < capacity()) {
        shift_up_from(pos);
      } else {
        auto tmp_storages = make_storages(grown_capacity(s + 1));
        move_elements_into(tmp_storages, pos);
        adopt_storages(tmp_storages);
      }
      ++curr_size;
      return nullptr;
    } else if (s < capacity()) {
      // args may refer to an element that is about to be shifted along, so
      // build the new value first (as std::vector::emplace does).
      T value(std::forward<Args>(args)...);
      shift_up_from(pos);
      T* const ptr = emplace_at(pos, std::move(value));
      ++curr_size;
      return ptr;
    } else {
      // Reallocating: build the new value in the new storage first (args
      // may refer into the old one), then move the old values around it.
      auto tmp_storages = make_storages(grown_capacity(s + 1));
      T* const ptr =
          construct_in(tmp_storages, pos, std::forward<Args>(args)...);
      move_elements_into(tmp_storages, pos);
      adopt_storages(tmp_storages);
      ++curr_size;
      return ptr;
    }
  }

  /// @brief Assigns a copy of @p t to every slot, engaging all of them
  /// @param t The value to copy into each slot. It may be one of this
  /// vector's own elements.
  void fill(const T& t) {
    // emplace_at() destroys a slot before rebuilding it, so if t lives in
    // this vector, work from a copy of it.
    if (points_into_storage(std::addressof(t))) {
      const T value(t);
      fill_from(value);
    } else {
      fill_from(t);
    }
  }

  /// @brief Empties every slot, destroying any values they held
  /// @note Unlike clear(), this leaves size() unchanged.
  void fill(std::nullopt_t) {
    for (size_t i = 0; i < size(); ++i) {
      reset(i);
    }
  }

  /// @brief Empties the slot at @p pos, destroying any value it held
  /// @param pos The slot index. It must be less than capacity().
  void reset(size_t pos) {
    if (is_set(pos)) {
      reset_bit(pos);
      if (const auto* arr = data()) std::destroy_at(arr + pos);
    }
  }

  /// @brief Changes the number of slots to @p s
  /// @param s The new size. Slots added by growing start out empty; slots
  /// removed by shrinking have their values destroyed.
  void resize(size_t s) {
    if (s < size()) {
      for (size_t i = s; i < size(); ++i) {
        reset(i);
      }
      curr_size = s;
    } else if (s > size()) {
      reserve(s);
      curr_size = s;
    }
  }

  /// @brief Removes the slot at @p pos, shifting every later slot down one
  /// position
  /// @param pos The slot index. Out-of-range indices are ignored.
  /// @note If a move throws while shifting, the vector stays valid, with
  /// nothing leaked, but the later slots may be partly shifted.
  void erase(size_t pos) {
    if (pos >= size()) return;

    reset(pos);
    for (size_t i = pos + 1; i < size(); ++i) {
      if (is_set(i)) {
        emplace_at(i - 1, std::move(*(data() + i)));
        reset(i);
      } else {
        reset(i - 1);
      }
    }
    --curr_size;
  }

  /// @brief Destroys every value and reduces the size to zero
  /// @note The capacity is left alone.
  void clear() {
    for (size_t i = 0; i < size(); ++i) {
      reset(i);
    }
    curr_size = 0;
  }

  /// @brief Grows the capacity to at least @p s slots
  /// @param s The capacity to make room for. Smaller values are ignored.
  /// @note If this throws, the vector is unchanged.
  void reserve(size_t s) {
    if (capacity() >= s) return;
    maybe_reallocate_and_copy_exact(s);
  }

  /// @brief Returns the number of slots, engaged or not
  /// @return The current size
  [[nodiscard]] size_t size() const { return curr_size; }

  /// @brief Returns how many slots fit without reallocating
  /// @return The current capacity
  [[nodiscard]] size_t capacity() const {
    return storages.template get<DATA_STORE_IND>().size();
  }

  /// @brief Returns an iterator to the first slot
  /// @return An iterator over every slot, engaged or not
  [[nodiscard]] const_iterator begin() const {
    return const_iterator(0, *this);
  }

  /// @brief Returns an iterator past the last slot
  /// @return The end iterator
  [[nodiscard]] const_iterator end() const {
    return const_iterator(size(), *this);
  }
};

}  // namespace misc
