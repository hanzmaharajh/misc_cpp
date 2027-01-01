#include <gtest/gtest.h>
#include <misc/dense_index_map.h>

#include <memory>
#include <utility>

// NOTE: these tests use the nullable-handle accessors (`operator[]` and
// `*iterator` return a pointer that is null for a disengaged slot). gtest's
// ASSERT_NE(p, nullptr) is not a null check GCC can follow through at -O3,
// so every subsequent dereference trips -Wnull-dereference. Same suppression
// (and same TODO) as dense_index_map_test.cpp.
// TODO Sort this out. There's an issue with the iterators.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnull-dereference"
#endif

// Regression test for: in the dense_dynamic_index_map<size_t, Value,
// identity> specialization, const_iterator::operator->() builds its return
// value as
//   wrapper{ std::pair{ind, arr.base_type::operator[](ind)} }
// -- missing both the dereference of the returned pointer and the
// explicit pair<const Key, const Value&> type that the non-const
// operator->() uses. This constructs a pair<size_t, const Value*> where a
// pair<const Key, const Value&> is expected, which shouldn't compile.
TEST(dense_index_map_regression, ConstIteratorArrow) {
  misc::dense_dynamic_index_map<size_t, std::shared_ptr<int>> m;
  m.emplace(2, std::make_shared<int>(2));

  const auto& const_map = m;
  auto it = const_map.find(2);
  ASSERT_NE(it, const_map.end());
  EXPECT_EQ((*it).first, 2u);
  ASSERT_NE((*it).second, nullptr);
  EXPECT_EQ(*(*it).second, 2);
}

TEST(dense_index_map_regression, ConstIteratorStarStillWorks) {
  // operator*() const already dereferences correctly; this is here mainly
  // so a future change to operator*() and operator->() can be compared.
  misc::dense_dynamic_index_map<size_t, std::shared_ptr<int>> m;
  m.emplace(2, std::make_shared<int>(2));

  const auto& const_map = m;
  auto it = const_map.find(2);
  ASSERT_NE(it, const_map.end());
  EXPECT_EQ((*it).first, 2u);
  EXPECT_EQ(*(*it).second, 2);
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <iterator>
#include <type_traits>

namespace {
// Exposes the capacity of the map's storage, which the map itself keeps
// protected.
template <typename Key>
struct CapacityProbe : misc::dense_dynamic_index_map<Key, int> {
  [[nodiscard]] size_t storage_capacity() const { return this->capacity(); }
};

template <typename Key>
size_t reallocations_for_sequential_inserts(size_t n) {
  CapacityProbe<Key> map;
  size_t reallocations = 0;
  size_t capacity = map.storage_capacity();
  for (size_t k = 0; k < n; ++k) {
    map[static_cast<Key>(k)] = static_cast<int>(k);
    if (map.storage_capacity() != capacity) {
      ++reallocations;
      capacity = map.storage_capacity();
    }
  }
  return reallocations;
}
}  // namespace

// Regression test for: operator[] grew the storage to exactly key + 1, so
// filling the map in key order reallocated on every insert -- O(n^2).
TEST(dense_dynamic_index_map_regression, SequentialInsertsGrowGeometrically) {
  // Both the general template and the size_t specialisation.
  EXPECT_LE(reallocations_for_sequential_inserts<int>(1000), 12u);
  EXPECT_LE(reallocations_for_sequential_inserts<size_t>(1000), 12u);
}

TEST(dense_dynamic_index_map_regression, SequentialInsertsKeepTheirValues) {
  misc::dense_dynamic_index_map<int, int> map;
  for (int k = 0; k < 100; ++k) map[k] = k * 2;
  for (int k = 0; k < 100; ++k) EXPECT_EQ(map[k], k * 2);
  EXPECT_EQ(std::distance(map.begin(), map.end()), 100);
}

// Regression test for: the iterators held a reference to their map, so
// they could not be assigned.
TEST(dense_dynamic_index_map_regression, IteratorsAreAssignable) {
  using General = misc::dense_dynamic_index_map<int, int>;
  using Specialised = misc::dense_dynamic_index_map<size_t, int>;
  static_assert(std::is_copy_assignable_v<General::iterator>);
  static_assert(std::is_copy_assignable_v<General::const_iterator>);
  static_assert(std::is_copy_assignable_v<Specialised::iterator>);
  static_assert(std::is_copy_assignable_v<Specialised::const_iterator>);
  static_assert(std::is_default_constructible_v<General::iterator>);
  static_assert(std::is_default_constructible_v<Specialised::const_iterator>);

  Specialised map;
  map[3] = 1;
  auto it = map.begin();
  it = map.end();
  EXPECT_EQ(it, map.end());
}
