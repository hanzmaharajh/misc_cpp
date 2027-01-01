#include <gtest/gtest.h>
#include <misc/semaphore.h>
#include <misc/strong_arithmetic_types.h>

#include <limits>
#include <type_traits>

// Regression test for: release() had no default, though acquire() takes one
// unit by default.
TEST(semaphore_regression, ReleaseDefaultsToOneUnit) {
  misc::semaphore<> sem(2);
  sem.acquire();
  sem.acquire();
  EXPECT_FALSE(sem.try_acquire());
  sem.release();
  EXPECT_TRUE(sem.try_acquire());
}

namespace {
struct MetresTag {};
using Metres = misc::strong_arithmetic_type<MetresTag, int, misc::Addable>;
}  // namespace

// Regression test for: numeric_limits of a strong type returned the bare
// underlying type from min(), max() and the rest.
TEST(strong_arithmetic_type_regression, NumericLimitsReturnTheStrongType) {
  static_assert(
      std::is_same_v<decltype(std::numeric_limits<Metres>::max()), Metres>);
  static_assert(
      std::is_same_v<decltype(std::numeric_limits<Metres>::lowest()), Metres>);
  static_assert(std::numeric_limits<Metres>::is_integer);

  constexpr Metres max = std::numeric_limits<Metres>::max();
  static_assert(max.underlying_value() == std::numeric_limits<int>::max());
  EXPECT_EQ(std::numeric_limits<Metres>::min().underlying_value(),
            std::numeric_limits<int>::min());
}
