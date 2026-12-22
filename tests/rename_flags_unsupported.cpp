// Preloaded into test runs to behave like NFS and FUSE filesystems that reject renameat2 flags: a flagged
// rename within one mount fails with EINVAL, a cross-mount one still fails with EXDEV first, as in the kernel.
#include <array>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <fcntl.h>
#include <string_view>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {
  int flaggedRenameError(int fromDir, int toDir) {
    const auto* error = std::getenv("LUCIOLE_TEST_RENAME_ERROR");
    if (error && std::string_view(error) == "ENOSYS") {
      return ENOSYS;
    }
    struct statx from{};
    struct statx to{};
    if (statx(fromDir, "", AT_EMPTY_PATH, STATX_MNT_ID, &from) == 0
        && statx(toDir, "", AT_EMPTY_PATH, STATX_MNT_ID, &to) == 0
        && from.stx_mnt_id != to.stx_mnt_id) {
      return EXDEV;
    }
    return EINVAL;
  }

} // namespace

extern "C" long syscall(long sysno, ...) noexcept(noexcept(::syscall(0))) {
  va_list list;
  va_start(list, sysno);
  std::array<long, 6> args{};
  for (auto& arg : args) {
    arg = va_arg(list, long);
  }
  va_end(list);
  if (sysno == SYS_renameat2 && args[4] != 0) {
    errno = flaggedRenameError(static_cast<int>(args[0]), static_cast<int>(args[2]));
    return -1;
  }
  static const auto real = reinterpret_cast<decltype(&::syscall)>(dlsym(RTLD_NEXT, "syscall"));
  return real(sysno, args[0], args[1], args[2], args[3], args[4], args[5]);
}

extern "C" int renameat2(int oldfd, const char* _old, int newfd, const char* _new, unsigned int flags) noexcept {
  if (flags != 0) {
    errno = flaggedRenameError(oldfd, newfd);
    return -1;
  }
  return renameat(oldfd, _old, newfd, _new);
}
