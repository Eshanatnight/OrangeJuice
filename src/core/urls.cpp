#include "orange/urls.hpp"

#include <array>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#include <windows.h>

#include <shellapi.h>
#else
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#endif

namespace orange::urls {

void open_url(std::string_view url) {
    if (!url.starts_with("https://") && !url.starts_with("http://")) {
        throw std::invalid_argument("Only http:// and https:// URLs are permitted.");
    }

    const std::string owned(url);
#if defined(_WIN32)
    const HINSTANCE res = ShellExecuteA(nullptr, "open", owned.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<std::uintptr_t>(res) <= 32u) {
        throw std::runtime_error("Failed to open URL in default browser.");
    }
#else
#if defined(__APPLE__)
    constexpr const char* OPENER = "open";
#else
    constexpr const char* OPENER = "xdg-open";
#endif
    pid_t pid = 0;
    std::array<char*, 3> argv{const_cast<char*>(OPENER), const_cast<char*>(owned.c_str()), nullptr};
    if (posix_spawnp(&pid, OPENER, nullptr, nullptr, argv.data(), environ) != 0) {
        throw std::runtime_error(std::format("Failed to spawn '{}' for URL.", OPENER));
    }
    int status = 0;
    (void)waitpid(pid, &status, 0);
#endif
}

} // namespace orange::urls
