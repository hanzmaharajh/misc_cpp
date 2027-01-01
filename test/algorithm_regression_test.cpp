#include <gmock/gmock.h>
#include <gtest/gtest.h>
#include <misc/algorithm.h>

#include <array>
#include <set>
#include <vector>

namespace {
template <size_t Choose>
std::vector<std::array<int, Choose>> permutations_without_replacement(
    const std::vector<int>& v) {
  std::vector<std::array<int, Choose>> out;
  misc::visit_permutations_without_replacement<Choose>(
      v.begin(), v.end(), [&](auto... e) { out.push_back({e...}); });
  return out;
}
}  // namespace

// Regression test for: visit_permutations_without_replacement walked
// shifted suffixes of the range ([begin, end), [begin + 1, end), ...), which
// repeats positions and misses orderings. For five elements choose three
// that happens to give 60 calls, the right count, so a size check alone
// didn't notice.
TEST(permutations_without_replacement_regression, ExactPairs) {
  EXPECT_THAT(permutations_without_replacement<2>({1, 2, 3}),
              testing::UnorderedElementsAre(
                  std::array{1, 2}, std::array{1, 3}, std::array{2, 1},
                  std::array{2, 3}, std::array{3, 1}, std::array{3, 2}));
}

TEST(permutations_without_replacement_regression, EverySelectionIsDistinct) {
  const auto perms = permutations_without_replacement<3>({1, 2, 3, 4, 5});

  EXPECT_EQ(perms.size(), 60u);
  const std::set<std::array<int, 3>> unique(perms.begin(), perms.end());
  EXPECT_EQ(unique.size(), 60u);
  for (const auto& p : perms) {
    EXPECT_TRUE(p[0] != p[1] && p[0] != p[2] && p[1] != p[2]);
  }
}

TEST(permutations_without_replacement_regression, ChoosingTooManyCallsNothing) {
  EXPECT_TRUE(permutations_without_replacement<3>({1, 2}).empty());
  EXPECT_TRUE(permutations_without_replacement<0>({1, 2}).empty());
}

// Regression test for: visit_permutations_with_replacement didn't compile
// for Choose > 0 (its lambda bound `auto&` to a temporary tuple's
// elements), and asserted that the range held at least Choose elements --
// wrong when elements may be picked repeatedly.
TEST(permutations_with_replacement_regression, MayChooseMoreThanTheRangeHolds) {
  const std::vector<int> v{7};
  std::vector<std::array<int, 3>> out;
  misc::visit_permutations_with_replacement<3>(
      v.begin(), v.end(), [&](int a, int b, int c) { out.push_back({a, b, c}); });
  EXPECT_THAT(out, testing::ElementsAre(std::array{7, 7, 7}));
}

// Regression test for: transform_minmax_element returned the *first* of
// several equal maxima, where std::minmax_element returns the last.
TEST(transform_minmax_element_regression, TiesMatchStdMinmaxElement) {
  const std::vector<int> v{3, 1, 5, 1, 5, 2};
  const auto [min_it, max_it] =
      misc::transform_minmax_element(v.begin(), v.end(), [](int i) { return i; });
  const auto [std_min, std_max] = std::minmax_element(v.begin(), v.end());
  EXPECT_EQ(min_it, std_min);
  EXPECT_EQ(max_it, std_max);
  EXPECT_EQ(std::distance(v.begin(), max_it), 4);
}
