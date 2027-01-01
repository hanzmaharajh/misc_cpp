// Exception-safety tests for the container-like classes.
//
// Each test makes a constructor (or comparator, or size calculator) throw
// part way through an operation, then checks that the container is still
// valid and, where the class promises it, unchanged. ThrowerFixture checks
// on teardown that every Thrower was destroyed exactly once: a slot marked
// as holding a value before the value existed shows up as Thrower::live
// going negative, and a leak as it staying positive.

#include <gtest/gtest.h>
#include <misc/algorithm.h>
#include <misc/array_of_optional.h>
#include <misc/array_of_variant.h>
#include <misc/component_table.h>
#include <misc/dense_index_map.h>
#include <misc/minmax_heap.h>
#include <misc/size_aware_cache.h>
#include <misc/vector_of_optional.h>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "test.h"

namespace {

// The value in a slot, or nullopt if it is empty. Tests compare this rather
// than dereferencing the slot's pointer, so a failure reports an empty slot
// instead of crashing -- and GCC's -Wnull-dereference has nothing to flag.
std::optional<int> value_of(const Thrower* p) {
  if (p == nullptr) return std::nullopt;
  return p->v;
}
std::optional<int> value_of(const int* p) {
  if (p == nullptr) return std::nullopt;
  return *p;
}

// ---------------------------------------------------------------------------
// vector_of_optional

using VectorOfOptionalExceptions = ThrowerFixture;

TEST_F(VectorOfOptionalExceptions, EmplaceBackThrowWithSpareCapacity) {
  misc::vector_of_optional<Thrower> v;
  v.reserve(4);
  v.emplace_back(1);
  v.emplace_back(2);

  Thrower::throw_after = 0;
  EXPECT_THROW(v.emplace_back(3), std::runtime_error);

  ASSERT_EQ(v.size(), 2u);
  EXPECT_EQ(value_of(v[0]), 1);
  EXPECT_EQ(value_of(v[1]), 2);
  EXPECT_EQ(Thrower::live, 2);
}

TEST_F(VectorOfOptionalExceptions, EmplaceBackThrowBuildingNewValueOnRealloc) {
  misc::vector_of_optional<Thrower> v;
  v.emplace_back(1);
  v.emplace_back(2);
  ASSERT_EQ(v.size(), v.capacity());
  const auto capacity = v.capacity();

  Thrower::throw_after = 0;  // the new value itself
  EXPECT_THROW(v.emplace_back(3), std::runtime_error);

  ASSERT_EQ(v.size(), 2u);
  EXPECT_EQ(v.capacity(), capacity);
  EXPECT_EQ(value_of(v[0]), 1);
  EXPECT_EQ(value_of(v[1]), 2);
  EXPECT_EQ(Thrower::live, 2);
}

TEST_F(VectorOfOptionalExceptions, EmplaceBackThrowRelocatingOldValues) {
  misc::vector_of_optional<Thrower> v;
  v.emplace_back(1);
  v.emplace_back(2);
  const auto capacity = v.capacity();

  // The new value is built first; then relocating value 0 succeeds and
  // relocating value 1 throws.
  Thrower::throw_after = 2;
  EXPECT_THROW(v.emplace_back(3), std::runtime_error);

  // Thrower's move can throw, so relocation copied: the originals are
  // untouched.
  ASSERT_EQ(v.size(), 2u);
  EXPECT_EQ(v.capacity(), capacity);
  EXPECT_EQ(value_of(v[0]), 1);
  EXPECT_EQ(value_of(v[1]), 2);
  EXPECT_EQ(Thrower::live, 2);
}

TEST_F(VectorOfOptionalExceptions, ReserveThrowLeavesVectorUnchanged) {
  misc::vector_of_optional<Thrower> v;
  v.emplace_back(1);
  v.emplace_back(2);
  const auto capacity = v.capacity();

  Thrower::throw_after = 1;
  EXPECT_THROW(v.reserve(10), std::runtime_error);

  EXPECT_EQ(v.capacity(), capacity);
  ASSERT_EQ(v.size(), 2u);
  EXPECT_EQ(value_of(v[0]), 1);
  EXPECT_EQ(value_of(v[1]), 2);
}

TEST_F(VectorOfOptionalExceptions, EmplaceAtThrowLeavesSlotEmpty) {
  misc::vector_of_optional<Thrower> v;
  v.emplace_back(1);

  Thrower::throw_after = 0;
  EXPECT_THROW(v.emplace_at(0, 2), std::runtime_error);

  EXPECT_EQ(v.size(), 1u);
  EXPECT_EQ(v[0], nullptr);
  EXPECT_EQ(Thrower::live, 0);
}

TEST_F(VectorOfOptionalExceptions, InsertThrowOnReallocLeavesVectorUnchanged) {
  misc::vector_of_optional<Thrower> v;
  v.emplace_back(1);
  v.emplace_back(2);

  Thrower::throw_after = 1;  // new value built, first relocation throws
  EXPECT_THROW(v.emplace(1, 9), std::runtime_error);

  ASSERT_EQ(v.size(), 2u);
  EXPECT_EQ(value_of(v[0]), 1);
  EXPECT_EQ(value_of(v[1]), 2);
}

TEST_F(VectorOfOptionalExceptions, CopyConstructorThrowDoesNotLeak) {
  misc::vector_of_optional<Thrower> v;
  for (int i = 0; i < 3; ++i) v.emplace_back(i);

  Thrower::throw_after = 2;  // the third copy throws
  EXPECT_THROW(misc::vector_of_optional<Thrower>{v}, std::runtime_error);
  EXPECT_EQ(Thrower::live, 3);
}

TEST_F(VectorOfOptionalExceptions, CopyAssignThrowLeavesTargetUnchanged) {
  misc::vector_of_optional<Thrower> source;
  for (int i = 0; i < 3; ++i) source.emplace_back(i);
  misc::vector_of_optional<Thrower> target;
  target.emplace_back(42);

  Thrower::throw_after = 1;
  EXPECT_THROW(target = source, std::runtime_error);

  ASSERT_EQ(target.size(), 1u);
  EXPECT_EQ(value_of(target[0]), 42);
}

// ---------------------------------------------------------------------------
// array_of_optional

using ArrayOfOptionalExceptions = ThrowerFixture;
using ThrowerArray = misc::array_of_optional<Thrower, 3>;

TEST_F(ArrayOfOptionalExceptions, EmplaceThrowLeavesSlotEmpty) {
  misc::array_of_optional<Thrower, 3> a;
  a.emplace(0, 1);

  Thrower::throw_after = 0;
  EXPECT_THROW(a.emplace(0, 2), std::runtime_error);

  EXPECT_EQ(a[0], nullptr);
  EXPECT_EQ(Thrower::live, 0);
}

TEST_F(ArrayOfOptionalExceptions, CopyConstructorThrowDoesNotLeak) {
  misc::array_of_optional<Thrower, 3> a;
  for (size_t i = 0; i < 3; ++i) a.emplace(i, static_cast<int>(i));

  Thrower::throw_after = 2;
  EXPECT_THROW(ThrowerArray{a}, std::runtime_error);
  EXPECT_EQ(Thrower::live, 3);
}

TEST_F(ArrayOfOptionalExceptions, CopyAssignThrowLeavesTargetEmpty) {
  misc::array_of_optional<Thrower, 3> a;
  for (size_t i = 0; i < 3; ++i) a.emplace(i, static_cast<int>(i));
  misc::array_of_optional<Thrower, 3> b;
  b.emplace(1, 42);

  Thrower::throw_after = 1;
  EXPECT_THROW(b = a, std::runtime_error);

  for (size_t i = 0; i < 3; ++i) EXPECT_EQ(b[i], nullptr);
  EXPECT_EQ(Thrower::live, 3);
}

TEST(ArrayOfOptionalNoexcept, CopyIsNoexceptOnlyWhenTheElementsIs) {
  static_assert(
      std::is_nothrow_copy_constructible_v<misc::array_of_optional<int, 2>>);
  static_assert(!std::is_nothrow_copy_constructible_v<
                misc::array_of_optional<Thrower, 2>>);
  static_assert(!std::is_nothrow_move_constructible_v<
                misc::array_of_optional<Thrower, 2>>);
}

// ---------------------------------------------------------------------------
// array_of_variant

using ArrayOfVariantExceptions = ThrowerFixture;
using IntOrThrower = misc::array_of_variant<3, int, Thrower>;

TEST_F(ArrayOfVariantExceptions, EmplaceThrowLeavesDefaultAlternative) {
  IntOrThrower a;
  a.emplace<Thrower>(1, 5);

  Thrower::throw_after = 0;
  EXPECT_THROW(a.emplace<Thrower>(1, 6), std::runtime_error);

  // Never valueless: the slot holds a value-initialised alternative 0.
  ASSERT_NE(a.get_if<int>(1), nullptr);
  EXPECT_EQ(value_of(a.get_if<int>(1)), 0);
  EXPECT_EQ(Thrower::live, 0);
}

TEST_F(ArrayOfVariantExceptions, CopyConstructorThrowDoesNotLeak) {
  IntOrThrower a;
  for (size_t i = 0; i < 3; ++i) a.emplace<Thrower>(i, static_cast<int>(i));

  Thrower::throw_after = 2;
  EXPECT_THROW(IntOrThrower{a}, std::runtime_error);
  EXPECT_EQ(Thrower::live, 3);
}

TEST_F(ArrayOfVariantExceptions, CopyAssignThrowLeavesDefaults) {
  IntOrThrower a;
  for (size_t i = 0; i < 3; ++i) a.emplace<Thrower>(i, static_cast<int>(i));
  IntOrThrower b;
  b.emplace<Thrower>(0, 42);

  Thrower::throw_after = 1;
  EXPECT_THROW(b = a, std::runtime_error);

  for (size_t i = 0; i < 3; ++i) {
    ASSERT_NE(b.get_if<int>(i), nullptr) << i;
    EXPECT_EQ(value_of(b.get_if<int>(i)), 0);
  }
  EXPECT_EQ(Thrower::live, 3);
}

TEST_F(ArrayOfVariantExceptions, DefaultConstructorThrowDoesNotLeak) {
  using ThrowerFirst = misc::array_of_variant<3, Thrower, int>;
  Thrower::throw_after = 2;
  EXPECT_THROW(ThrowerFirst{}, std::runtime_error);
  EXPECT_EQ(Thrower::live, 0);
}

// ---------------------------------------------------------------------------
// component_table

using ComponentTableExceptions = ThrowerFixture;

template <typename Table>
size_t count_live(Table& table) {
  size_t n = 0;
  table.template visit_any<>([&](auto, auto*...) { ++n; });
  return n;
}

TEST_F(ComponentTableExceptions, EmplaceThrowLeavesNoComponent) {
  misc::component_table<4, Thrower> table;
  const auto id = table.create_entity();
  table.emplace<Thrower>(id, 1);

  Thrower::throw_after = 0;
  EXPECT_THROW(table.emplace<Thrower>(id, 2), std::runtime_error);

  EXPECT_TRUE(table.is_alive(id));
  EXPECT_EQ(table.get_if<Thrower>(id), nullptr);
  EXPECT_EQ(Thrower::live, 0);
}

TEST_F(ComponentTableExceptions, InsertThrowDestroysTheNewEntity) {
  misc::component_table<2, int, Thrower> table;
  const Thrower t{7};

  Thrower::throw_after = 0;  // copying t into the table throws
  EXPECT_THROW(table.insert(5, t), std::runtime_error);

  // Nothing was left behind: no entity, and its id and row are free again.
  EXPECT_EQ(count_live(table), 0u);
  EXPECT_TRUE(table.is_alive(table.create_entity()));
  EXPECT_TRUE(table.is_alive(table.create_entity()));
  EXPECT_FALSE(table.is_alive(table.create_entity()));
}

TEST_F(ComponentTableExceptions, CreateAndEmplaceThrowDestroysTheNewEntity) {
  misc::component_table<1, Thrower> table;

  Thrower::throw_after = 0;
  EXPECT_THROW(table.create_and_emplace<Thrower>(3), std::runtime_error);

  EXPECT_EQ(count_live(table), 0u);
  EXPECT_TRUE(table.is_alive(table.create_entity()));
}

TEST_F(ComponentTableExceptions, CompactThrowKeepsEveryIdValid) {
  misc::component_table<4, Thrower> table;
  std::vector<misc::component_table<4, Thrower>::entity_id> ids;
  for (int i = 0; i < 4; ++i) {
    ids.push_back(std::get<0>(table.create_and_emplace<Thrower>(i)));
  }
  // Free rows 0 and 1, so that compacting has to move the other two.
  table.destroy(ids[0]);
  table.destroy(ids[1]);

  Thrower::throw_after = 0;  // the first move throws
  EXPECT_THROW(table.compact(), std::runtime_error);

  // Both surviving ids still reach their own components...
  EXPECT_EQ(table.get<Thrower>(ids[2]).v, 2);
  EXPECT_EQ(table.get<Thrower>(ids[3]).v, 3);
  // ...and the free lists still hand out exactly the two free slots.
  EXPECT_TRUE(table.is_alive(table.create_entity()));
  EXPECT_TRUE(table.is_alive(table.create_entity()));
  EXPECT_FALSE(table.is_alive(table.create_entity()));

  // Once nothing throws, compacting works and keeps the values.
  table.compact();
  EXPECT_EQ(table.get<Thrower>(ids[2]).v, 2);
  EXPECT_EQ(table.get<Thrower>(ids[3]).v, 3);
}

// ---------------------------------------------------------------------------
// dense_dynamic_index_map

using DenseIndexMapExceptions = ThrowerFixture;

TEST_F(DenseIndexMapExceptions, EmplaceThrowAddsNoEntry) {
  misc::dense_dynamic_index_map<size_t, Thrower> map;
  map.emplace(0, 1);

  Thrower::throw_after = 0;
  EXPECT_THROW(map.emplace(5, 2), std::runtime_error);

  EXPECT_EQ(map.find(5), map.end());
  EXPECT_EQ(std::distance(map.begin(), map.end()), 1);
  EXPECT_EQ(Thrower::live, 1);

  // The key can still be inserted afterwards.
  EXPECT_TRUE(map.emplace(5, 3).second);
  ASSERT_NE(map.find(5), map.end());
  EXPECT_EQ(map[5].v, 3);
}

// ---------------------------------------------------------------------------
// minmax_heap

// A comparator that throws on its Nth call
struct ThrowingLess {
  std::shared_ptr<int> calls_left = std::make_shared<int>(-1);
  bool operator()(int l, int r) const {
    if (*calls_left == 0) {
      *calls_left = -1;
      throw std::runtime_error("ThrowingLess");
    }
    if (*calls_left > 0) --*calls_left;
    return l < r;
  }
};

TEST(MinmaxHeapExceptions, ComparatorThrowingDuringPushLeavesAValidHeap) {
  int throws = 0;
  // Pushing makes only a few comparisons, so the later values of throw_at
  // may not be reached; those runs just check an ordinary push.
  for (int throw_at = 0; throw_at < 6; ++throw_at) {
    ThrowingLess comp;
    misc::minmax_heap<int, ThrowingLess> heap(comp);
    for (int v : {50, 10, 90, 30, 70, 20, 80, 40, 60}) heap.push(v);
    const auto size_before = heap.size();

    *comp.calls_left = throw_at;
    try {
      heap.push(5);
    } catch (const std::runtime_error&) {
      ++throws;
    }

    const auto seq = heap.extract_sequence();
    EXPECT_TRUE(misc::is_minmax_heap(seq.begin(), seq.end())) << throw_at;
    EXPECT_GE(seq.size(), size_before);
    EXPECT_LE(seq.size(), size_before + 1);
  }
  EXPECT_GE(throws, 2) << "the comparator never threw mid-push";
}

TEST(MinmaxHeapExceptions, ComparatorThrowingDuringPopLeavesAValidHeap) {
  for (int throw_at = 0; throw_at < 6; ++throw_at) {
    for (const bool pop_front : {true, false}) {
      ThrowingLess comp;
      misc::minmax_heap<int, ThrowingLess> heap(comp);
      for (int v : {50, 10, 90, 30, 70, 20, 80, 40, 60}) heap.push(v);

      *comp.calls_left = throw_at;
      try {
        if (pop_front) {
          heap.pop_front();
        } else {
          heap.pop_back();
        }
      } catch (const std::runtime_error&) {
      }

      const auto seq = heap.extract_sequence();
      EXPECT_TRUE(misc::is_minmax_heap(seq.begin(), seq.end()))
          << throw_at << " " << pop_front;
    }
  }
}

// ---------------------------------------------------------------------------
// LRUCache

struct ThrowingSize {
  std::shared_ptr<bool> fail = std::make_shared<bool>(false);
  size_t operator()(const std::string& s) const {
    if (*fail) throw std::runtime_error("ThrowingSize");
    return s.size();
  }
};

TEST(LRUCacheExceptions, SizeCalculatorThrowAddsNoEntry) {
  ThrowingSize sizer;
  misc::LRUCache<int, std::string, misc::CachingStrategy::LRU, ThrowingSize>
      cache(100, 50, sizer);
  cache.insert({1, "one"});

  *sizer.fail = true;
  EXPECT_THROW(cache.insert({2, "two"}), std::runtime_error);
  *sizer.fail = false;

  // Before the fix, key 2 was left in the map with an iterator to nothing.
  EXPECT_EQ(cache.fetch(2), nullptr);
  EXPECT_EQ(cache.size(), 1u);
  EXPECT_EQ(cache.cache_size(), 3u);

  const auto [value, inserted] = cache.insert({2, "two"});
  EXPECT_TRUE(inserted);
  EXPECT_EQ(value, "two");
  EXPECT_EQ(cache.cache_size(), 6u);
}

// ---------------------------------------------------------------------------
// transform_sort / partition_transform

// A sort key that counts how many exist, to catch the scope guard
// destroying a key that was never built.
struct CountedKey {
  static inline int live = 0;
  int v;
  explicit CountedKey(int val) : v{val} { ++live; }
  CountedKey(const CountedKey& o) : v{o.v} { ++live; }
  ~CountedKey() { --live; }
  bool operator<(const CountedKey& o) const { return v < o.v; }
};

TEST(AlgorithmExceptions, TransformSortThrowDestroysOnlyBuiltKeys) {
  CountedKey::live = 0;
  std::vector<int> v{5, 3, 1, 4, 2};
  int calls = 0;
  EXPECT_THROW(misc::transform_sort(v.begin(), v.end(),
                                    [&](int i) {
                                      if (++calls == 3) {
                                        throw std::runtime_error("op");
                                      }
                                      return CountedKey{i};
                                    }),
               std::runtime_error);
  EXPECT_EQ(CountedKey::live, 0);
  EXPECT_EQ(v, (std::vector<int>{5, 3, 1, 4, 2}));
}

TEST(AlgorithmExceptions, PartitionTransformThrowDestroysOnlyBuiltKeys) {
  CountedKey::live = 0;
  std::vector<int> v{5, 3, 1, 4, 2};
  int calls = 0;
  EXPECT_THROW(misc::partition_transform(
                   v.begin(), v.end(),
                   [&](int i) {
                     if (++calls == 3) throw std::runtime_error("op");
                     return CountedKey{i};
                   },
                   [](const CountedKey& k) { return k.v % 2 == 0; }),
               std::runtime_error);
  EXPECT_EQ(CountedKey::live, 0);
}

}  // namespace
