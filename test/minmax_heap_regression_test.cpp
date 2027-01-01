#include <gtest/gtest.h>
#include <misc/minmax_heap.h>

#include <random>
#include <type_traits>
#include <vector>

// Regression test for: is_minmax_heap only compared each element with its
// parent, so it accepted {5, 10, 6, 3} -- where 3, not the root 5, is the
// smallest. It must also compare each element with its grandparent.
TEST(is_minmax_heap_regression, RejectsGrandparentViolations) {
  const std::vector<int> min_level_violation{5, 10, 6, 3};
  EXPECT_FALSE(
      misc::is_minmax_heap(min_level_violation.begin(), min_level_violation.end()));

  // 20 at index 8 sits below the max-level 10 at index 2.
  const std::vector<int> max_level_violation{1, 10, 9, 2, 3, 4, 5, 20};
  EXPECT_FALSE(misc::is_minmax_heap(max_level_violation.begin(),
                                    max_level_violation.end()));

  const std::vector<int> valid{1, 10, 9, 2, 3, 4, 5, 8};
  EXPECT_TRUE(misc::is_minmax_heap(valid.begin(), valid.end()));
}

// With is_minmax_heap checking properly, the heap operations are checked
// properly too.
TEST(minmax_heap_regression, RandomOperationsKeepTheInvariant) {
  std::mt19937 rng(12345);
  std::uniform_int_distribution<int> value(0, 1000);
  std::uniform_int_distribution<int> op(0, 3);

  misc::minmax_heap<int> heap;
  for (int step = 0; step < 2000; ++step) {
    const int o = op(rng);
    if (o <= 1 || heap.empty()) {
      heap.push(value(rng));
    } else if (o == 2) {
      heap.pop_front();
    } else {
      heap.pop_back();
    }
    auto seq = heap.extract_sequence();
    ASSERT_TRUE(misc::is_minmax_heap(seq.begin(), seq.end())) << step;
    heap.adopt_sequence(decltype(heap)::minmax_heap_range_t{}, std::move(seq));
  }
}

namespace {
// Records a move-assignment onto itself, which not every type supports.
struct SelfMoveDetector {
  static inline bool self_moved = false;
  int v = 0;
  SelfMoveDetector(int i) : v{i} {}
  SelfMoveDetector(const SelfMoveDetector&) = default;
  SelfMoveDetector(SelfMoveDetector&&) = default;
  SelfMoveDetector& operator=(const SelfMoveDetector&) = default;
  SelfMoveDetector& operator=(SelfMoveDetector&& o) {
    if (&o == this) self_moved = true;
    v = o.v;
    return *this;
  }
  bool operator<(const SelfMoveDetector& o) const { return v < o.v; }
};
}  // namespace

// Regression test for: pop_front() on a one-element heap moved the element
// onto itself.
TEST(minmax_heap_regression, PopFrontOfSingleElementDoesNotSelfMove) {
  misc::minmax_heap<SelfMoveDetector> heap;
  heap.push(SelfMoveDetector{1});
  SelfMoveDetector::self_moved = false;

  heap.pop_front();

  EXPECT_TRUE(heap.empty());
  EXPECT_FALSE(SelfMoveDetector::self_moved);
}

// Regression test for: the constructor taking a sequence was noexcept, but
// it reorders the elements, which calls the comparator.
TEST(minmax_heap_regression, SequenceConstructorIsNotNoexcept) {
  static_assert(std::is_nothrow_default_constructible_v<misc::minmax_heap<int>>);
  static_assert(!std::is_nothrow_constructible_v<misc::minmax_heap<int>,
                                                 std::vector<int>>);
}
