#include <gtest/gtest.h>
#include <misc/file.h>

#include <array>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>

namespace {
std::filesystem::path temp_path(const std::string& name) {
  return std::filesystem::temp_directory_path() / name;
}

std::string read_all(FILE* f) {
  std::array<char, 1024> buf{};
  const auto n = std::fread(buf.data(), 1, buf.size(), f);
  return std::string(buf.data(), n);
}
}  // namespace

TEST(shell_quote, QuotesEveryCharacterLiterally) {
  EXPECT_EQ(misc::shell_quote("plain"), "'plain'");
  EXPECT_EQ(misc::shell_quote("a b"), "'a b'");
  EXPECT_EQ(misc::shell_quote("it's"), "'it'\\''s'");
  EXPECT_EQ(misc::shell_quote("$(x); `y` | z"), "'$(x); `y` | z'");
  EXPECT_EQ(misc::shell_quote(""), "''");
}

// Regression test for: open() was documented to fall back to fopen for an
// extension with no handler, but returned an empty handle instead.
TEST(FileOpener_regression, UnregisteredExtensionFallsBackToFopen) {
  const auto path = temp_path("misc_file_opener_fallback.txt");
  {
    const auto f = misc::fopen_ptr(path.c_str(), "w");
    ASSERT_TRUE(f);
    std::fputs("plain text", f.get());
  }

  const misc::FileOpener opener;
  {
    const auto f = opener.open(path, "r");
    ASSERT_TRUE(f);
    EXPECT_EQ(read_all(f.get()), "plain text");
  }
  std::filesystem::remove(path);
}

// Regression test for: register_ext_handler() was documented to keep the
// existing handler and return false, but replaced it (insert_or_assign).
TEST(FileOpener_regression, RegisteringATakenExtensionKeepsTheFirstHandler) {
  misc::FileOpener opener;
  int first_calls = 0;
  int second_calls = 0;
  EXPECT_TRUE(opener.register_ext_handler(
      ".ext", [&](const std::filesystem::path&, const char*) {
        ++first_calls;
        return misc::FILE_uptr{nullptr, &std::fclose};
      }));
  EXPECT_FALSE(opener.register_ext_handler(
      ".ext", [&](const std::filesystem::path&, const char*) {
        ++second_calls;
        return misc::FILE_uptr{nullptr, &std::fclose};
      }));

  (void)opener.open("file.ext", "r");

  EXPECT_EQ(first_calls, 1);
  EXPECT_EQ(second_calls, 0);
}

#ifdef __linux__

namespace {
class CompressedOpener : public misc::CommonCompressedFileOpener {
 public:
  using misc::CommonCompressedFileOpener::is_executable_on_path;
};
}  // namespace

// Regression test for: the path was pasted into a shell command unquoted,
// so spaces broke it and shell syntax in a file name was executed.
TEST(CommonCompressedFileOpener_regression, FileNameIsNotInterpretedByTheShell) {
  if (!CompressedOpener::is_executable_on_path("gzip")) {
    GTEST_SKIP() << "gzip not found";
  }
  // A command injected through the file name would run in this process's
  // working directory and create the marker there. (The name itself can't
  // hold a '/'.)
  const auto marker = std::filesystem::current_path() / "misc_injected_marker";
  std::filesystem::remove(marker);
  const auto path = temp_path(
      "misc it's a ;touch misc_injected_marker; $(touch misc_injected_marker).gz");

  const CompressedOpener opener;
  {
    const auto w = opener.open(path, "w");
    ASSERT_TRUE(w);
    std::fputs("hello", w.get());
  }
  {
    const auto r = opener.open(path, "r");
    ASSERT_TRUE(r);
    EXPECT_EQ(read_all(r.get()), "hello");
  }

  EXPECT_TRUE(std::filesystem::exists(path));
  EXPECT_FALSE(std::filesystem::exists(marker)) << "the shell ran the name";
  std::filesystem::remove(path);
  std::filesystem::remove(marker);
}

// Regression test for: zstd was registered for ".zstd"; its files end in
// ".zst".
TEST(CommonCompressedFileOpener_regression, ZstdUsesTheZstExtension) {
  if (!CompressedOpener::is_executable_on_path("zstd")) {
    GTEST_SKIP() << "zstd not found";
  }
  const CompressedOpener opener;
  EXPECT_TRUE(opener.is_ext_registered(".zst"));
  EXPECT_FALSE(opener.is_ext_registered(".zstd"));
}

#endif
