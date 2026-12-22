#pragma once

#include "orange/crypto.hpp"
#include "orange/gaming_platform.hpp"
#include "orange/mandarin_file.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace orange {

struct GameProfileMeta {
    std::string gp_type = "MandarinDSSS";
    std::string gp_version = "1.0.0.0";

    bool operator==(const GameProfileMeta&) const = default;
};

struct MandarinGameProfile {
    GameProfileMeta meta;
    std::string game_title;
    GamingPlatformEnum platform = GamingPlatformEnum::Other;
    std::string app_id;
    std::string base64_gp_icon;
    std::uint64_t mandarin_seed = 0;
    std::uint32_t parse_variant = 0;
    MandarinFileFlavor mandarin_file_flavor = MandarinFileFlavor::Default;

    bool operator==(const MandarinGameProfile&) const = default;
};

class GameProfileManager {
public:
    static constexpr std::string_view NEW_PROFILE_NAME = "New Profile";
    static constexpr std::string_view ENCRYPTED_EXTENSION = ".bin";
    static constexpr std::string_view JSON_EXTENSION = ".json";

    explicit GameProfileManager(std::filesystem::path default_directory = {});

    void set_encryptor(std::string_view base64_key);
    void clear_encryptor() noexcept { encryption_key_.reset(); }

    [[nodiscard]] const MandarinGameProfile& profile() const noexcept { return profile_; }
    [[nodiscard]] MandarinGameProfile& mutable_profile() noexcept { return profile_; }

    [[nodiscard]] const std::string& current_profile_name() const noexcept { return current_profile_name_; }
    void set_current_profile_name(std::string_view name);

    [[nodiscard]] std::filesystem::path directory() const;
    [[nodiscard]] std::filesystem::path file_path() const;

    void new_profile();
    void load(const std::filesystem::path& file_path);
    void load_from_string(std::string_view data, std::string_view profile_name);
    void save(const std::optional<std::filesystem::path>& file_path = std::nullopt) const;
    [[nodiscard]] std::string prepare_data() const;

    [[nodiscard]] static std::string sanitize_file_name(std::string_view file_name);

private:
    void apply_loaded_profile(
        MandarinGameProfile loaded, std::string_view profile_name, std::optional<std::filesystem::path> directory);

    std::filesystem::path default_directory_;
    std::optional<std::filesystem::path> current_directory_;
    std::string current_profile_name_;
    MandarinGameProfile profile_;
    std::optional<std::array<std::uint8_t, AES256_KEY_SIZE>> encryption_key_;
};

} // namespace orange
