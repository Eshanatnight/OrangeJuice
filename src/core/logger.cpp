#include "orange/logger.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <format>
#include <fstream>
#include <iostream>

namespace orange {
namespace {

std::tm utc_time_safe(std::time_t raw_time) noexcept {
    std::tm tm_buf{};
#if defined(_WIN32)
    gmtime_s(&tm_buf, &raw_time);
#else
    gmtime_r(&raw_time, &tm_buf);
#endif
    return tm_buf;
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

std::string csv_escape(std::string_view field) {
    const bool needs_quotes = field.find_first_of(",\"\r\n") != std::string_view::npos;
    if (!needs_quotes) {
        return std::string(field);
    }
    std::string out;
    out.reserve(field.size() + 2u);
    out.push_back('"');
    for (const char ch : field) {
        if (ch == '"') {
            out.push_back('"');
        }
        out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

std::size_t entry_byte_size(const LogEntry& entry) noexcept {
    return 8u + sizeof(LogSeverity) + entry.group.size() + entry.message.size();
}

std::string format_console_line(const LogEntry& entry) {
    const std::string ts = format_timestamp_utc(entry.timestamp);
    if (entry.group.empty()) {
        return std::format("[{}] {}: {}", to_string(entry.level), ts, entry.message);
    }
    return std::format("[{}] {}: [Group: {}] {}", to_string(entry.level), ts, entry.group, entry.message);
}

bool starts_with_icase(std::string_view text, std::string_view prefix) noexcept {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(text[i])) != std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

std::string_view platform_description() noexcept {
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#else
    return "Unknown OS";
#endif
}

} // namespace

std::string_view to_string(LogSeverity severity) noexcept {
    switch (severity) {
    case LogSeverity::Trace:
        return "Trace";
    case LogSeverity::Debug:
        return "Debug";
    case LogSeverity::Info:
        return "Info";
    case LogSeverity::Warning:
        return "Warning";
    case LogSeverity::Error:
        return "Error";
    case LogSeverity::Critical:
        return "Critical";
    }
    return "Info";
}

std::string format_timestamp_utc(std::chrono::system_clock::time_point tp) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch()) % 1000;
    const auto tm = utc_time_safe(std::chrono::system_clock::to_time_t(tp));
    return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
        tm.tm_hour, tm.tm_min, tm.tm_sec, ms.count());
}

void ConsoleLogProvider::log(const LogEntry& entry) {
    std::cout << format_console_line(entry) << '\n';
}

void ConsoleLogProvider::flush() {
    std::cout.flush();
}

CallbackLogProvider::CallbackLogProvider(Callback callback) : callback_(std::move(callback)) {}

void CallbackLogProvider::log(const LogEntry& entry) {
    if (callback_) {
        callback_(entry.message);
    }
}

FileLogProvider::FileLogProvider(std::filesystem::path logs_root_dir, std::size_t max_log_files)
    : logs_root_dir_(std::move(logs_root_dir)), max_log_files_(max_log_files) {}

std::filesystem::path FileLogProvider::current_log_file_path() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return logs_root_dir_ / current_log_file_name_;
}

std::vector<std::filesystem::path> FileLogProvider::log_file_list() const {
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    if (!std::filesystem::exists(logs_root_dir_, ec)) {
        return files;
    }
    for (const auto& entry : std::filesystem::directory_iterator(logs_root_dir_, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const auto name = entry.path().filename().string();
        if (entry.path().extension() == ".log" && starts_with_icase(name, "log")) {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end(), std::greater<>{});
    return files;
}

void FileLogProvider::create_log_file() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::error_code ec;
    std::filesystem::create_directories(logs_root_dir_, ec);

    const auto existing = [&] {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(logs_root_dir_, ec)) {
            if (ec) {
                break;
            }
            if (!entry.is_regular_file(ec)) {
                continue;
            }
            const auto name = entry.path().filename().string();
            if (entry.path().extension() == ".log" && starts_with_icase(name, "log")) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end(), std::greater<>{});
        return files;
    }();

    if (max_log_files_ > 0u && existing.size() >= max_log_files_) {
        const std::size_t to_remove = existing.size() - max_log_files_ + 1u;
        for (std::size_t i = existing.size() - to_remove; i < existing.size(); ++i) {
            std::filesystem::remove(existing[i], ec);
        }
    }

    const auto now = std::chrono::system_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
    const auto tm = local_time_safe(std::chrono::system_clock::to_time_t(now));
    current_log_file_name_ = std::format("log_{:04}{:02}{:02}{:02}{:02}{:02}{:03}.log", tm.tm_year + 1900,
        tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, ms.count());

    std::ofstream out(logs_root_dir_ / current_log_file_name_, std::ios::trunc);
    if (out) {
        out << "Timestamp,LogLevel,Group,Message\n";
    }
}

void FileLogProvider::log(const LogEntry& entry) {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.push(entry);
    current_buffer_size_ += entry_byte_size(entry);
    if (current_buffer_size_ > DEFAULT_MAX_BUFFER_SIZE) {
        flush_locked();
        current_buffer_size_ = 0;
    }
}

void FileLogProvider::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    flush_locked();
}

void FileLogProvider::flush_locked() {
    if (queue_.empty() || current_log_file_name_.empty()) {
        return;
    }
    std::ofstream out(logs_root_dir_ / current_log_file_name_, std::ios::app);
    if (!out) {
        return;
    }
    while (!queue_.empty()) {
        const LogEntry entry = std::move(queue_.front());
        queue_.pop();
        out << csv_escape(format_timestamp_utc(entry.timestamp)) << ',' << to_string(entry.level) << ','
            << csv_escape(entry.group) << ',' << csv_escape(entry.message) << '\n';
    }
}

void SimpleLogger::add_provider(std::shared_ptr<ILogProvider> provider, bool write_file_header) {
    if (!provider) {
        return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (write_file_header) {
        LogEntry header;
        header.level = LogSeverity::Info;
        header.message = std::format(
            "Log created for {} v{} | OS: {}", logged_app_name_, ORANGE_APP_VERSION, platform_description());
        provider->log(header);
        provider->flush();
    }
    providers_.push_back(std::move(provider));
}

void SimpleLogger::clear_providers() {
    std::lock_guard<std::mutex> lock(mutex_);
    providers_.clear();
}

void SimpleLogger::log(LogSeverity severity, std::string_view message, std::string_view group) {
    const auto snapshot = [&] {
        std::lock_guard<std::mutex> lock(mutex_);
        if (static_cast<int>(severity) < static_cast<int>(min_severity_)) {
            return std::vector<std::shared_ptr<ILogProvider>>{};
        }
        return providers_;
    }();
    if (snapshot.empty()) {
        return;
    }

    LogEntry entry;
    entry.level = severity;
    entry.group.assign(group);
    entry.message.assign(message);
    for (const auto& provider : snapshot) {
        provider->log(entry);
    }
}

void SimpleLogger::log_trace(std::string_view message, std::string_view group) {
    log(LogSeverity::Trace, message, group);
}

void SimpleLogger::log_debug(std::string_view message, std::string_view group) {
    log(LogSeverity::Debug, message, group);
}

void SimpleLogger::log_info(std::string_view message, std::string_view group) {
    log(LogSeverity::Info, message, group);
}

void SimpleLogger::log_warning(std::string_view message, std::string_view group) {
    log(LogSeverity::Warning, message, group);
}

void SimpleLogger::log_error(std::string_view message, std::string_view group) {
    log(LogSeverity::Error, message, group);
}

void SimpleLogger::log_critical(std::string_view message, std::string_view group) {
    log(LogSeverity::Critical, message, group);
}

void SimpleLogger::flush() {
    const auto snapshot = [&] {
        std::lock_guard<std::mutex> lock(mutex_);
        return providers_;
    }();
    for (const auto& provider : snapshot) {
        provider->flush();
    }
}

} // namespace orange
