#include <gtest/gtest.h>
#include <misc/tagged_ptr.h>

#include <cstdint>
#include <utility>

namespace {
// Aligned to 8 so the pointer has three spare bits for the tag.
struct alignas(8) Counted {
  static inline int live = 0;
  Counted() { ++live; }
  ~Counted() { --live; }
};
}  // namespace

// Regression test for: unique_tagged_ptr's move constructor and move
// assignment didn't compile -- the base had no default constructor, and in
// the array version the raw bits sat behind a private base.
TEST(unique_tagged_ptr_regression, MoveTransfersOwnership) {
  Counted::live = 0;
  {
    misc::unique_tagged_ptr<Counted> a(new Counted, 3);
    misc::unique_tagged_ptr<Counted> b(std::move(a));
    EXPECT_EQ(b.tag(), 3u);
    EXPECT_NE(b.get(), nullptr);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    EXPECT_EQ(a.get(), nullptr);

    misc::unique_tagged_ptr<Counted> c(new Counted, 1);
    c = std::move(b);  // deletes c's old pointee
    EXPECT_EQ(Counted::live, 1);
    EXPECT_EQ(c.tag(), 3u);

    auto& alias = c;
    c = std::move(alias);  // self-move keeps the pointee
    EXPECT_NE(c.get(), nullptr);
    EXPECT_EQ(Counted::live, 1);
  }
  EXPECT_EQ(Counted::live, 0);
}

TEST(unique_tagged_ptr_regression, ArrayMoveTransfersOwnership) {
  Counted::live = 0;
  {
    misc::unique_tagged_ptr<Counted[]> a(new Counted[3], 1);
    misc::unique_tagged_ptr<Counted[]> b(std::move(a));
    EXPECT_EQ(Counted::live, 3);
    // NOLINTNEXTLINE(bugprone-use-after-move)
    EXPECT_EQ(a.get(), nullptr);

    misc::unique_tagged_ptr<Counted[]> c(new Counted[2], 0);
    c = std::move(b);
    EXPECT_EQ(Counted::live, 3);
    EXPECT_EQ(c.tag(), 1u);
  }
  EXPECT_EQ(Counted::live, 0);
}

// Regression test for: variant_tagged_ptr allowed one type fewer than the
// tag bits can hold. With 2-byte alignment there is one tag bit: two types.
TEST(variant_tagged_ptr_regression, UsesEveryTagValue) {
  std::int16_t i = 1;
  std::uint16_t u = 2;
  misc::variant_tagged_ptr<2, std::int16_t, std::uint16_t> p(&i);
  EXPECT_EQ(p.index(), 0u);
  p.reset(&u);
  EXPECT_EQ(p.index(), 1u);
  ASSERT_NE(p.get_as<std::uint16_t>(), nullptr);
  EXPECT_EQ(*p.get_as<std::uint16_t>(), 2);
}
