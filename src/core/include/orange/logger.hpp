#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <string_view>
#include <vector>

namespace orange {

enum class LogSeverity : std::int32_t { Trace = 0, Debug = 1, Info = 2, Warning = 3, Error = 4, Critical = 5 };

[[nodiscard]] std::string_view to_string(LogSeverity severity) noexcept;

struct LogEntry {
    std::chrono::system_clock::time_point timestamp = std::chrono::system_clock::now();
    LogSeverity level = LogSeverity::Info;
    std::string group;
    std::string message;
};

[[nodiscard]] std::string format_timestamp_utc(std::chrono::system_clock::time_point tp);

class ILogProvider {
public:
    virtual ~ILogProvider() = default;

    ILogProvider(const ILogProvider&) = delete;
    ILogProvider& operator=(const ILogProvider&) = delete;
    ILogProvider(ILogProvider&&) = delete;
    ILogProvider& operator=(ILogProvider&&) = delete;

    virtual void log(const LogEntry& entry) = 0;
    virtual void flush() = 0;

protected:
    ILogProvider() = default;
};

class ConsoleLogProvider final : public ILogProvider {
public:
    void log(const LogEntry& entry) override;
    void flush() override;
};

class CallbackLogProvider final : public ILogProvider {
public:
    using Callback = std::function<void(const std::string&)>;

    explicit CallbackLogProvider(Callback callback);

    void log(const LogEntry& entry) override;
    void flush() override {}

private:
    Callback callback_;
};

class FileLogProvider final : public ILogProvider {
public:
    static constexpr std::size_t DEFAULT_MAX_BUFFER_SIZE = std::size_t{4} * 1024u * 1024u;

    explicit FileLogProvider(std::filesystem::path logs_root_dir, std::size_t max_log_files = 2);

    void create_log_file();
    [[nodiscard]] std::filesystem::path current_log_file_path() const;
    [[nodiscard]] std::vector<std::filesystem::path> log_file_list() const;

    void log(const LogEntry& entry) override;
    void flush() override;

private:
    void flush_locked();

    std::filesystem::path logs_root_dir_;
    std::size_t max_log_files_;
    std::string current_log_file_name_;
    mutable std::mutex mutex_;
    std::queue<LogEntry> queue_;
    std::size_t current_buffer_size_ = 0;
};

class SimpleLogger {
public:
    SimpleLogger() = default;

    void set_logged_app_name(std::string name) {
        std::lock_guard<std::mutex> lock(mutex_);
        logged_app_name_ = std::move(name);
    }

    void set_min_severity(LogSeverity min_severity) noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        min_severity_ = min_severity;
    }

    void add_provider(std::shared_ptr<ILogProvider> provider, bool write_file_header = false);
    void clear_providers();

    void log(LogSeverity severity, std::string_view message, std::string_view group = {});
    void log_trace(std::string_view message, std::string_view group = {});
    void log_debug(std::string_view message, std::string_view group = {});
    void log_info(std::string_view message, std::string_view group = {});
    void log_warning(std::string_view message, std::string_view group = {});
    void log_error(std::string_view message, std::string_view group = {});
    void log_critical(std::string_view message, std::string_view group = {});

    void flush();

private:
    mutable std::mutex mutex_;
    std::string logged_app_name_;
    LogSeverity min_severity_ = LogSeverity::Trace;
    std::vector<std::shared_ptr<ILogProvider>> providers_;
};

} // namespace orange
