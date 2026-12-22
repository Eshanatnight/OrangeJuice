#include "file_dialogs.hpp"

#include <nfd.h>

#include <vector>

namespace orange::gui {
namespace {

struct NfdGuard {
    bool initialized = false;
    NfdGuard() { initialized = (NFD_Init() == NFD_OKAY); }
    ~NfdGuard() {
        if (initialized) {
            NFD_Quit();
        }
    }
    NfdGuard(const NfdGuard&) = delete;
    NfdGuard& operator=(const NfdGuard&) = delete;
    NfdGuard(NfdGuard&&) = delete;
    NfdGuard& operator=(NfdGuard&&) = delete;
};

std::vector<nfdfilteritem_t> to_nfd_filters(std::span<const DialogFilter> filters) {
    std::vector<nfdfilteritem_t> out;
    out.reserve(filters.size());
    for (const auto& f : filters) {
        out.push_back(nfdfilteritem_t{f.name, f.spec});
    }
    return out;
}

} // namespace

std::optional<std::filesystem::path> open_file_dialog(
    std::span<const DialogFilter> filters, const std::filesystem::path& default_dir) {
    const NfdGuard guard;
    if (!guard.initialized) {
        return std::nullopt;
    }

    const auto nfd_filters = to_nfd_filters(filters);
    const std::string dir_str = default_dir.empty() ? std::string{} : default_dir.string();
    nfdu8char_t* out_path = nullptr;
    const nfdresult_t result = NFD_OpenDialogU8(&out_path, nfd_filters.empty() ? nullptr : nfd_filters.data(),
        static_cast<nfdfiltersize_t>(nfd_filters.size()), dir_str.empty() ? nullptr : dir_str.c_str());

    if (result == NFD_OKAY && out_path != nullptr) {
        std::filesystem::path path(out_path);
        NFD_FreePathU8(out_path);
        return path;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> pick_folder_dialog(const std::filesystem::path& default_dir) {
    const NfdGuard guard;
    if (!guard.initialized) {
        return std::nullopt;
    }

    const std::string dir_str = default_dir.empty() ? std::string{} : default_dir.string();
    nfdu8char_t* out_path = nullptr;
    const nfdresult_t result = NFD_PickFolderU8(&out_path, dir_str.empty() ? nullptr : dir_str.c_str());

    if (result == NFD_OKAY && out_path != nullptr) {
        std::filesystem::path path(out_path);
        NFD_FreePathU8(out_path);
        return path;
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> save_file_dialog(
    std::span<const DialogFilter> filters, std::string_view default_name, const std::filesystem::path& default_dir) {
    const NfdGuard guard;
    if (!guard.initialized) {
        return std::nullopt;
    }

    const auto nfd_filters = to_nfd_filters(filters);
    const std::string dir_str = default_dir.empty() ? std::string{} : default_dir.string();
    const std::string name_str(default_name);
    nfdu8char_t* out_path = nullptr;
    const nfdresult_t result = NFD_SaveDialogU8(&out_path, nfd_filters.empty() ? nullptr : nfd_filters.data(),
        static_cast<nfdfiltersize_t>(nfd_filters.size()), dir_str.empty() ? nullptr : dir_str.c_str(),
        name_str.empty() ? nullptr : name_str.c_str());

    if (result == NFD_OKAY && out_path != nullptr) {
        std::filesystem::path path(out_path);
        NFD_FreePathU8(out_path);
        return path;
    }
    return std::nullopt;
}

} // namespace orange::gui
