#include "orange/directories.hpp"

#include "orange/mandarin_file.hpp"

#include <array>
#include <chrono>
#include <ctime>
#include <format>
#include <stdexcept>
#include <vector>

#if defined(_WIN32)
#include <windows.h>

#include <shellapi.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <spawn.h>
#include <sys/wait.h>
extern char** environ;
#else
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace orange::directories {
namespace {

std::filesystem::path detect_executable_dir() {
#if defined(_WIN32)
    std::wstring buf(MAX_PATH, L'\0');
    const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (len > 0 && len < buf.size()) {
        buf.resize(len);
        return std::filesystem::path(buf).parent_path();
    }
#elif defined(__APPLE__)
    std::uint32_t size = 0;
    (void)_NSGetExecutablePath(nullptr, &size);
    if (size > 0) {
        std::string buf(size, '\0');
        if (_NSGetExecutablePath(buf.data(), &size) == 0) {
            std::error_code ec;
            const auto canonical = std::filesystem::weakly_canonical(buf.c_str(), ec);
            if (!ec) {
                return canonical.parent_path();
            }
            return std::filesystem::path(buf.c_str()).parent_path();
        }
    }
#else
    std::error_code ec;
    const auto exe = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec) {
        return exe.parent_path();
    }
#endif
    return std::filesystem::current_path();
}

std::tm local_time_safe(std::time_t raw_time) noexcept {
    std::tm tm_buf{};
#if defined(_WIN32)
    localtime_s(&tm_buf, &raw_time);
#else
    localtime_r(&raw_time, &tm_buf);
#endif
    return tm_buf;
}

#if !defined(_WIN32)
void spawn_opener(const char* prog, const std::string& target) {
    pid_t pid = 0;
    std::array<char*, 3> argv{const_cast<char*>(prog), const_cast<char*>(target.c_str()), nullptr};
    const int rc = posix_spawnp(&pid, prog, nullptr, nullptr, argv.data(), environ);
    if (rc != 0) {
        throw std::runtime_error(std::format("Failed to spawn '{}'.", prog));
    }
    int status = 0;
    (void)waitpid(pid, &status, 0);
}
#endif

} // namespace

const std::filesystem::path& root_path() {
    static const std::filesystem::path ROOT = detect_executable_dir();
    return ROOT;
}

const std::filesystem::path& output_dir() {
    static const std::filesystem::path OUTPUT = root_path() / "_OUTPUT";
    return OUTPUT;
}

const std::filesystem::path& profiles_dir() {
    static const std::filesystem::path PROFILES = root_path() / "_profiles";
    return PROFILES;
}

std::filesystem::path new_output_directory(std::string_view action) {
    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    const auto tm = local_time_safe(std::chrono::system_clock::to_time_t(now));
    const std::string folder = std::format("{:04}-{:02}-{:02}_{:02}{:02}{:02}{:03}_{}", tm.tm_year + 1900,
        tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ms.count(), action);
    return output_dir() / folder;
}

std::string trim_directory_separator(std::string_view path) {
    while (!path.empty() && (path.back() == '/' || path.back() == '\\')) {
        path.remove_suffix(1);
    }
    return std::string(path);
}

std::vector<std::filesystem::path> save_data_files(const std::filesystem::path& input_dir) {
    std::error_code ec;
    if (!std::filesystem::exists(input_dir, ec) || !std::filesystem::is_directory(input_dir, ec)) {
        throw std::runtime_error(std::format("Input path '{}' is not a valid directory.", input_dir.string()));
    }

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(input_dir, ec)) {
        if (ec) {
            throw std::runtime_error(std::format("Failed to enumerate '{}': {}", input_dir.string(), ec.message()));
        }
        if (entry.is_regular_file(ec) && entry.path().extension() == MandarinFile::FILE_EXTENSION) {
            files.push_back(entry.path());
        }
    }
    if (files.empty()) {
        throw std::runtime_error("No files found to process.");
    }
    return files;
}

void open_directory(const std::filesystem::path& path) {
    if (path.empty()) {
        return;
    }
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    if (ec) {
        throw std::runtime_error(std::format("Failed to create directory '{}': {}", path.string(), ec.message()));
    }

#if defined(_WIN32)
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#elif defined(__APPLE__)
    spawn_opener("open", path.string());
#else
    spawn_opener("xdg-open", path.string());
#endif
}

} // namespace orange::directories
