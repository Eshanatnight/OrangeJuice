#pragma once

#include "orange/gaming_platform.hpp"
#include "orange/logger.hpp"
#include "orange/mandarin_deencryptor.hpp"
#include "orange/mandarin_file.hpp"
#include "orange/progress.hpp"

#include <filesystem>
#include <stop_token>

namespace orange {

class Core {
public:
    Core(SimpleLogger& logger, ProgressReporter& progress_reporter) noexcept
        : logger_(&logger), progress_reporter_(&progress_reporter) {}

    [[nodiscard]] MandarinDeencryptor& deencryptor() noexcept { return deencryptor_; }
    [[nodiscard]] const MandarinDeencryptor& deencryptor() const noexcept { return deencryptor_; }

    [[nodiscard]] MandarinFileFlavor mandarin_file_flavor() const noexcept { return mandarin_file_flavor_; }
    void set_mandarin_file_flavor(MandarinFileFlavor flavor) noexcept { mandarin_file_flavor_ = flavor; }

    void decrypt_files(const std::filesystem::path& input_dir,
        const IGamingPlatform& gaming_platform,
        std::stop_token stop_token = {});

    void encrypt_files(const std::filesystem::path& input_dir,
        const IGamingPlatform& gaming_platform,
        std::stop_token stop_token = {});

    void resign_files(const std::filesystem::path& input_dir,
        const IGamingPlatform& gaming_platform,
        std::stop_token stop_token = {});

    // On match, writes the discovered user ID string into gaming_platform via set_user_id_input.
    [[nodiscard]] bool bruteforce_user_id(
        const std::filesystem::path& input_dir, IGamingPlatform& gaming_platform, std::stop_token stop_token = {});

private:
    void log_all_tasks_completed(const ProgressTracker& tracker, const ErrorCounter& errors) const;

    SimpleLogger* logger_;
    ProgressReporter* progress_reporter_;
    MandarinDeencryptor deencryptor_;
    MandarinFileFlavor mandarin_file_flavor_ = MandarinFileFlavor::Default;
};

} // namespace orange
