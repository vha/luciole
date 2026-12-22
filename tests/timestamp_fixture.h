#pragma once

#include "test_check.h"

#include <chrono>
#include <fcntl.h>
#include <filesystem>
#include <sys/stat.h>
#include <thread>

namespace test {
  inline void backdate(const std::filesystem::path& path) {
    const auto original = std::filesystem::last_write_time(path);
    std::filesystem::last_write_time(path, original - std::chrono::minutes(1));
    TEST_CHECK(std::filesystem::last_write_time(path) < original);
  }

  inline struct stat fileStamp(const std::filesystem::path& path) {
    struct stat stamp{};
    TEST_CHECK(::stat(path.c_str(), &stamp) == 0);
    return stamp;
  }

  // These edits deliberately preserve mtime. On coarse clocks, restoring it may
  // need another tick before the inode's change time distinguishes the edit.
  inline void restoreTimesAfterEdit(const std::filesystem::path& path, const struct stat& before) {
    const timespec times[]{before.st_atim, before.st_mtim};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
      TEST_CHECK(::utimensat(AT_FDCWD, path.c_str(), times, 0) == 0);
      const auto after = fileStamp(path);
      TEST_CHECK(after.st_mtim.tv_sec == before.st_mtim.tv_sec && after.st_mtim.tv_nsec == before.st_mtim.tv_nsec);
      if (after.st_ctim.tv_sec != before.st_ctim.tv_sec || after.st_ctim.tv_nsec != before.st_ctim.tv_nsec) {
        return;
      }
      TEST_CHECK(std::chrono::steady_clock::now() < deadline);
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
} // namespace test
