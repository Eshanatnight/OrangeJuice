#pragma once

#include "orange/logger.hpp"

#include <atomic>
#include <cstdint>
#include <format>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

namespace orange {

class ProgressTracker {
public:
    explicit ProgressTracker(std::int64_t total, std::int64_t start = 0) noexcept : current_(start), total_(total) {}

    void increment() noexcept { current_.fetch_add(1, std::memory_order_relaxed); }
    void increment_by(std::int64_t value) noexcept { current_.fetch_add(value, std::memory_order_relaxed); }

    [[nodiscard]] std::int64_t current() const noexcept { return current_.load(std::memory_order_relaxed); }
    [[nodiscard]] std::int64_t total() const noexcept { return total_; }

    [[nodiscard]] int percentage() const noexcept {
        if (total_ <= 0) {
            return 0;
        }
        return static_cast<int>((static_cast<double>(current()) / static_cast<double>(total_)) * 100.0);
    }

    [[nodiscard]] std::string to_string() const { return std::format("[{}/{}]", current(), total_); }

private:
    std::atomic<std::int64_t> current_{0};
    std::int64_t total_ = 0;
};

class ErrorCounter {
public:
    explicit ErrorCounter(SimpleLogger* logger = nullptr) noexcept : logger_(logger) {}

    [[nodiscard]] int errors() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        return errors_;
    }

    [[nodiscard]] int warnings() const noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        return warnings_;
    }

    void add_error() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        ++errors_;
    }

    void add_error(std::string_view message, std::string_view group = {}) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++errors_;
        }
        if (logger_ != nullptr) {
            logger_->log_error(message, group);
        }
    }

    void add_warning() noexcept {
        std::lock_guard<std::mutex> lock(mutex_);
        ++warnings_;
    }

    void add_warning(std::string_view message, std::string_view group = {}) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ++warnings_;
        }
        if (logger_ != nullptr) {
            logger_->log_warning(message, group);
        }
    }

    [[nodiscard]] std::string to_string() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return std::format("[Errors: {} | Warnings: {}]", errors_, warnings_);
    }

private:
    SimpleLogger* logger_;
    mutable std::mutex mutex_;
    int errors_ = 0;
    int warnings_ = 0;
};

class ProgressReporter {
public:
    using TextCallback = std::function<void(std::string_view)>;
    using ValueCallback = std::function<void(int)>;

    ProgressReporter() = default;
    ProgressReporter(TextCallback on_text, ValueCallback on_value)
        : on_text_(std::move(on_text)), on_value_(std::move(on_value)) {}

    void report(std::string_view message, int progress) const {
        if (on_text_) {
            on_text_(message);
        }
        if (on_value_) {
            on_value_(progress);
        }
    }

    void report(std::string_view message) const {
        if (on_text_) {
            on_text_(message);
        }
    }

    void report(int progress) const {
        if (on_value_) {
            on_value_(progress);
        }
    }

    void complete() const { report(100); }

private:
    TextCallback on_text_;
    ValueCallback on_value_;
};

} // namespace orange
