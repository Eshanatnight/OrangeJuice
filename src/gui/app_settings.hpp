#pragma once

#include "orange/crypto.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace orange::gui {

struct AppSettings {
    std::string user_id_input = "0";
    std::string user_id_output = "0";
    bool is_su = false;

    bool operator==(const AppSettings&) const = default;
};

class AppSettingsManager {
public:
    static constexpr std::string_view ENCRYPTED_FILE_NAME = "appsettings.bin";
    static constexpr std::string_view JSON_FILE_NAME = "appsettings.json";

    explicit AppSettingsManager(std::filesystem::path directory = {});

    void set_encryptor(std::string_view base64_key);
    [[nodiscard]] AppSettings& settings() noexcept { return settings_; }
    [[nodiscard]] const AppSettings& settings() const noexcept { return settings_; }

    void load();
    void save() const;

    [[nodiscard]] std::filesystem::path file_path() const;

private:
    std::filesystem::path directory_;
    AppSettings settings_;
    std::optional<std::array<std::uint8_t, AES256_KEY_SIZE>> encryption_key_;
};

} // namespace orange::gui
