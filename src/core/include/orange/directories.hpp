#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace orange::directories {

[[nodiscard]] const std::filesystem::path& root_path();
[[nodiscard]] const std::filesystem::path& output_dir();
[[nodiscard]] const std::filesystem::path& profiles_dir();

[[nodiscard]] std::filesystem::path new_output_directory(std::string_view action);
[[nodiscard]] std::string trim_directory_separator(std::string_view path);

// Returns all top-level save data files (*.bin) in input_dir.
// Throws std::runtime_error if directory is invalid or contains no matching files.
[[nodiscard]] std::vector<std::filesystem::path> save_data_files(const std::filesystem::path& input_dir);

// Creates path if missing and opens it in the platform's default file manager.
// Uses argument vectors (no shell invocation).
void open_directory(const std::filesystem::path& path);

} // namespace orange::directories
