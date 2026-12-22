#include "orange/core.hpp"

#include "orange/directories.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <format>
#include <fstream>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace orange {
namespace {

std::size_t worker_count() noexcept {
    const unsigned hw = std::thread::hardware_concurrency();
    return hw > 1u ? static_cast<std::size_t>(hw - 1u) : 1u;
}

std::vector<std::uint8_t> read_file_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) {
        throw std::runtime_error(std::format("Failed to open '{}'.", path.string()));
    }
    const auto end = in.tellg();
    if (end < 0) {
        throw std::runtime_error(std::format("Failed to determine size of '{}'.", path.string()));
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(end));
    in.seekg(0, std::ios::beg);
    if (!data.empty()) {
        in.read(reinterpret_cast<char*>(data.data()), end);
        if (!in) {
            throw std::runtime_error(std::format("Failed to read '{}'.", path.string()));
        }
    }
    return data;
}

void write_file_bytes(const std::filesystem::path& path, std::span<const std::uint8_t> data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error(std::format("Failed to open '{}' for writing.", path.string()));
    }
    if (!data.empty()) {
        out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!out) {
            throw std::runtime_error(std::format("Failed to write '{}'.", path.string()));
        }
    }
}

template <typename Fn> void run_parallel_files(std::size_t file_count, const std::stop_token& stop_token, Fn&& fn) {
    if (file_count == 0u) {
        return;
    }
    const std::size_t threads = std::min(worker_count(), file_count);
    std::atomic<std::size_t> next_index{0};
    std::vector<std::jthread> workers;
    workers.reserve(threads);
    for (std::size_t t = 0; t < threads; ++t) {
        workers.emplace_back([&]() {
            while (!stop_token.stop_requested()) {
                const std::size_t idx = next_index.fetch_add(1u, std::memory_order_relaxed);
                if (idx >= file_count) {
                    break;
                }
                fn(idx);
            }
        });
    }
}

} // namespace

void Core::log_all_tasks_completed(const ProgressTracker& tracker, const ErrorCounter& errors) const {
    logger_->log_info(std::format("{} All tasks completed. {}", tracker.to_string(), errors.to_string()));
}

void Core::decrypt_files(
    const std::filesystem::path& input_dir, const IGamingPlatform& gaming_platform, std::stop_token stop_token) {
    std::vector<std::filesystem::path> files;
    try {
        files = directories::save_data_files(input_dir);
    } catch (const std::exception& ex) {
        logger_->log_warning(ex.what());
        return;
    }

    ProgressTracker tracker(static_cast<std::int64_t>(files.size()));
    ErrorCounter errors(logger_);
    logger_->log_info(std::format("Decrypting [{}] files...", tracker.total()));

    std::uint64_t user_id_input = 0;
    try {
        user_id_input = gaming_platform.get_parsed_user_id_input();
    } catch (const std::exception& ex) {
        logger_->log_error(ex.what());
        return;
    }

    const auto output_dir = directories::new_output_directory("decrypted");
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
        logger_->log_error(
            std::format("Failed to create output directory '{}': {}", output_dir.string(), ec.message()));
        return;
    }

    run_parallel_files(files.size(), stop_token, [&](std::size_t idx) {
        const std::string file_name = files[idx].filename().string();
        const std::string group = std::format("Task {}", idx);
        try {
            const auto data = read_file_bytes(files[idx]);
            MandarinFile mandarin_file(deencryptor_, mandarin_file_flavor_);
            mandarin_file.set_file_data(data, true);
            if (!mandarin_file.is_encrypted()) {
                errors.add_warning(
                    std::format("{} The [{}] file is not encrypted, skipping...", tracker.to_string(), file_name),
                    group);
            } else {
                logger_->log_info(std::format("{} Decrypting the [{}] file...", tracker.to_string(), file_name), group);
                mandarin_file.decrypt_file(user_id_input);
                write_file_bytes(output_dir / file_name, mandarin_file.data());
                logger_->log_info(std::format("{} Decrypted the [{}] file.", tracker.to_string(), file_name), group);
            }
        } catch (const std::exception& ex) {
            errors.add_error(
                std::format("{} Failed to decrypt [{}]: {}", tracker.to_string(), file_name, ex.what()), group);
        }
        tracker.increment();
        progress_reporter_->report(tracker.percentage());
    });

    if (stop_token.stop_requested()) {
        errors.add_warning("Operation canceled.");
    } else {
        log_all_tasks_completed(tracker, errors);
    }
    progress_reporter_->complete();
}

void Core::encrypt_files(
    const std::filesystem::path& input_dir, const IGamingPlatform& gaming_platform, std::stop_token stop_token) {
    std::vector<std::filesystem::path> files;
    try {
        files = directories::save_data_files(input_dir);
    } catch (const std::exception& ex) {
        logger_->log_warning(ex.what());
        return;
    }

    ProgressTracker tracker(static_cast<std::int64_t>(files.size()));
    ErrorCounter errors(logger_);
    logger_->log_info(std::format("Encrypting [{}] files...", tracker.total()));

    std::uint64_t user_id_output = 0;
    try {
        user_id_output = gaming_platform.get_parsed_user_id_output();
    } catch (const std::exception& ex) {
        logger_->log_error(ex.what());
        return;
    }

    const auto output_dir =
        directories::new_output_directory("encrypted") / std::string(gaming_platform.user_id_output());
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
        logger_->log_error(
            std::format("Failed to create output directory '{}': {}", output_dir.string(), ec.message()));
        return;
    }

    run_parallel_files(files.size(), stop_token, [&](std::size_t idx) {
        const std::string file_name = files[idx].filename().string();
        const std::string group = std::format("Task {}", idx);
        try {
            const auto data = read_file_bytes(files[idx]);
            MandarinFile mandarin_file(deencryptor_, mandarin_file_flavor_);
            mandarin_file.set_file_data(data);
            if (mandarin_file.is_encrypted()) {
                errors.add_warning(
                    std::format("{} The [{}] file is already encrypted, skipping...", tracker.to_string(), file_name),
                    group);
            } else {
                logger_->log_info(std::format("{} Encrypting the [{}] file...", tracker.to_string(), file_name), group);
                mandarin_file.encrypt_file(user_id_output);
                write_file_bytes(output_dir / file_name, mandarin_file.get_file_data());
                logger_->log_info(std::format("{} Encrypted the [{}] file.", tracker.to_string(), file_name), group);
            }
        } catch (const std::exception& ex) {
            errors.add_error(
                std::format("{} Failed to encrypt [{}]: {}", tracker.to_string(), file_name, ex.what()), group);
        }
        tracker.increment();
        progress_reporter_->report(tracker.percentage());
    });

    if (stop_token.stop_requested()) {
        errors.add_warning("Operation canceled.");
    } else {
        log_all_tasks_completed(tracker, errors);
    }
    progress_reporter_->complete();
}

void Core::resign_files(
    const std::filesystem::path& input_dir, const IGamingPlatform& gaming_platform, std::stop_token stop_token) {
    std::vector<std::filesystem::path> files;
    try {
        files = directories::save_data_files(input_dir);
    } catch (const std::exception& ex) {
        logger_->log_warning(ex.what());
        return;
    }

    ProgressTracker tracker(static_cast<std::int64_t>(files.size()));
    ErrorCounter errors(logger_);
    logger_->log_info(std::format("Re-signing [{}] files...", tracker.total()));

    std::uint64_t user_id_input = 0;
    std::uint64_t user_id_output = 0;
    try {
        user_id_input = gaming_platform.get_parsed_user_id_input();
        user_id_output = gaming_platform.get_parsed_user_id_output();
    } catch (const std::exception& ex) {
        logger_->log_error(ex.what());
        return;
    }

    const auto output_dir =
        directories::new_output_directory("resigned") / std::string(gaming_platform.user_id_output());
    std::error_code ec;
    std::filesystem::create_directories(output_dir, ec);
    if (ec) {
        logger_->log_error(
            std::format("Failed to create output directory '{}': {}", output_dir.string(), ec.message()));
        return;
    }

    run_parallel_files(files.size(), stop_token, [&](std::size_t idx) {
        const std::string file_name = files[idx].filename().string();
        const std::string group = std::format("Task {}", idx);
        try {
            const auto data = read_file_bytes(files[idx]);
            MandarinFile mandarin_file(deencryptor_, mandarin_file_flavor_);
            mandarin_file.set_file_data(data);
            if (mandarin_file.is_encrypted()) {
                logger_->log_info(std::format("{} Decrypting the [{}] file...", tracker.to_string(), file_name), group);
                mandarin_file.decrypt_file(user_id_input);
            }
            logger_->log_info(std::format("{} Encrypting the [{}] file...", tracker.to_string(), file_name), group);
            mandarin_file.encrypt_file(user_id_output);
            write_file_bytes(output_dir / file_name, mandarin_file.get_file_data());
            logger_->log_info(std::format("{} Re-signed the [{}] file.", tracker.to_string(), file_name), group);
        } catch (const std::exception& ex) {
            errors.add_error(
                std::format("{} Failed to re-sign [{}]: {}", tracker.to_string(), file_name, ex.what()), group);
        }
        tracker.increment();
        progress_reporter_->report(tracker.percentage());
    });

    if (stop_token.stop_requested()) {
        errors.add_warning("Operation canceled.");
    } else {
        log_all_tasks_completed(tracker, errors);
    }
    progress_reporter_->complete();
}

bool Core::bruteforce_user_id(
    const std::filesystem::path& input_dir, IGamingPlatform& gaming_platform, std::stop_token stop_token) {
    std::vector<std::filesystem::path> files;
    try {
        files = directories::save_data_files(input_dir);
    } catch (const std::exception& ex) {
        logger_->log_warning(ex.what());
        return false;
    }

    const std::string file_name = files.front().filename().string();
    std::vector<std::uint8_t> data;
    try {
        data = read_file_bytes(files.front());
    } catch (const std::exception& ex) {
        logger_->log_error(std::format("Failed to read the [{}] file: {}", file_name, ex.what()));
        return false;
    }

    MandarinFile mandarin_file(deencryptor_, mandarin_file_flavor_);
    try {
        mandarin_file.set_file_data(data);
    } catch (const std::exception& ex) {
        logger_->log_error(std::format("Failed to process the [{}] file data: {}", file_name, ex.what()));
        return false;
    }

    if (!mandarin_file.is_encrypted()) {
        logger_->log_error(std::format("File [{}] is not encrypted so there is nothing to brute-force.", file_name));
        return false;
    }

    std::uint64_t state = 0;
    std::uint64_t target_mask = 0;
    try {
        const auto pair = mandarin_file.state_and_target_mask();
        state = pair.first;
        target_mask = pair.second;
    } catch (const std::exception& ex) {
        logger_->log_error(std::format("Failed to initialize brute-force state: {}", ex.what()));
        return false;
    }

    logger_->log_info("Brute-forcing UserID...");

    constexpr std::uint64_t TOTAL_IDS = static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()) + 1ull;
    constexpr std::uint64_t CHUNK_SIZE = 1'000'000ull;
    constexpr std::uint64_t PROGRESS_CHUNK = 10'000'000ull;

    std::atomic<std::uint64_t> next_start{0};
    std::atomic<std::uint64_t> processed{0};
    std::atomic<bool> found{false};
    std::uint32_t found_uid = 0;
    std::mutex found_mutex;

    {
        const std::size_t threads = worker_count();
        std::vector<std::jthread> workers;
        workers.reserve(threads);
        for (std::size_t t = 0; t < threads; ++t) {
            workers.emplace_back([&]() {
                std::uint64_t local_lap = 0;
                while (!stop_token.stop_requested() && !found.load(std::memory_order_acquire)) {
                    const std::uint64_t start = next_start.fetch_add(CHUNK_SIZE, std::memory_order_relaxed);
                    if (start >= TOTAL_IDS) {
                        break;
                    }
                    const std::uint64_t end = std::min(start + CHUNK_SIZE, TOTAL_IDS);
                    for (std::uint64_t ctr = start; ctr < end; ++ctr) {
                        if (stop_token.stop_requested() || found.load(std::memory_order_acquire)) {
                            break;
                        }
                        const auto candidate = static_cast<std::uint32_t>(ctr);
                        const std::uint64_t parsed = gaming_platform.parse_user_id(candidate) + state;
                        if (MandarinDeencryptor::try_parsed_user_id(parsed, target_mask)) {
                            std::lock_guard<std::mutex> lock(found_mutex);
                            if (!found.load(std::memory_order_relaxed)) {
                                found_uid = candidate;
                                found.store(true, std::memory_order_release);
                            }
                            break;
                        }
                        ++local_lap;
                    }

                    if (local_lap >= PROGRESS_CHUNK) {
                        const std::uint64_t done =
                            processed.fetch_add(local_lap, std::memory_order_relaxed) + local_lap;
                        local_lap = 0;
                        const double progress = static_cast<double>(done) / static_cast<double>(TOTAL_IDS);
                        progress_reporter_->report(
                            std::format("[{:.2f}%] Brute-forcing: {}", progress * 100.0, file_name),
                            static_cast<int>(progress * 100.0));
                    }
                }
            });
        }
    }

    if (found.load(std::memory_order_acquire)) {
        gaming_platform.set_user_id_input(std::to_string(found_uid));
        logger_->log_info(std::format("Found UserID: {}.", found_uid));
    } else if (stop_token.stop_requested()) {
        logger_->log_warning("Brute-force canceled.");
    } else {
        logger_->log_info("UserID not found.");
    }

    progress_reporter_->complete();
    return found.load(std::memory_order_acquire);
}

} // namespace orange
