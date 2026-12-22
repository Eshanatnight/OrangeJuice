#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace orange::gui {

struct DialogFilter {
    const char* name;
    const char* spec;
};

[[nodiscard]] std::optional<std::filesystem::path> open_file_dialog(
    std::span<const DialogFilter> filters, const std::filesystem::path& default_dir = {});

[[nodiscard]] std::optional<std::filesystem::path> pick_folder_dialog(const std::filesystem::path& default_dir = {});

[[nodiscard]] std::optional<std::filesystem::path> save_file_dialog(std::span<const DialogFilter> filters,
    std::string_view default_name = {},
    const std::filesystem::path& default_dir = {});

} // namespace orange::gui
