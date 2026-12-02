#pragma once
#ifdef __linux__
#include <cerrno>
#include <filesystem>
#include <system_error>
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace sentwin::platform {
inline void linux_rename_no_replace(const std::filesystem::path& source,
    const std::filesystem::path& destination, std::error_code& error) {
    // Fail closed on kernels/filesystems without RENAME_NOREPLACE. A separate
    // exists() followed by rename() could overwrite a raced empty directory.
    if (syscall(SYS_renameat2, AT_FDCWD, source.c_str(), AT_FDCWD,
            destination.c_str(), RENAME_NOREPLACE) != 0)
        error = std::error_code(errno, std::generic_category());
    else error.clear();
}
} // namespace sentwin::platform
#endif
