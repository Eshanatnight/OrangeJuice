#include "app_settings.hpp"

#include "orange/directories.hpp"

#include <nlohmann/json.hpp>

#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace orange::gui {
namespace {

using Json = nlohmann::json;

std::string serialize_settings(const AppSettings& s) {
    Json j;
    j["Meta"] = {
        {"Title", ""},
        {"Version", ORANGE_APP_VERSION},
    };
    j["AppSettings"] = {
        {"UserIdInput", s.user_id_input},
        {"UserIdOutput", s.user_id_output},
        {"IsSu", s.is_su},
    };
    return j.dump(2);
}

AppSettings deserialize_settings(std::string_view text) {
    const Json j = Json::parse(text);
    AppSettings s;
    const auto sec = j.find("AppSettings");
    if (sec == j.end() || !sec->is_object()) {
        throw std::runtime_error("Settings JSON is missing AppSettings object.");
    }
    if (sec->contains("UserIdInput") && sec->at("UserIdInput").is_string()) {
        s.user_id_input = sec->at("UserIdInput").get<std::string>();
    }
    if (sec->contains("UserIdOutput") && sec->at("UserIdOutput").is_string()) {
        s.user_id_output = sec->at("UserIdOutput").get<std::string>();
    }
    if (sec->contains("IsSu") && sec->at("IsSu").is_boolean()) {
        s.is_su = sec->at("IsSu").get<bool>();
    }
    return s;
}

} // namespace

AppSettingsManager::AppSettingsManager(std::filesystem::path directory)
    : directory_(directory.empty() ? directories::root_path() : std::move(directory)) {
    std::error_code ec;
    std::filesystem::create_directories(directory_, ec);
}

void AppSettingsManager::set_encryptor(std::string_view base64_key) {
    encryption_key_ = decode_aes256_key_base64(base64_key);
}

std::filesystem::path AppSettingsManager::file_path() const {
    return directory_ / (encryption_key_.has_value() ? ENCRYPTED_FILE_NAME : JSON_FILE_NAME);
}

void AppSettingsManager::load() {
    const auto path = file_path();
    if (!std::filesystem::exists(path)) {
        throw std::runtime_error("Settings file not found.");
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open settings file.");
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string data = ss.str();
    if (encryption_key_.has_value()) {
        data = decrypt_string_base64(data, *encryption_key_);
    }
    settings_ = deserialize_settings(data);
}

void AppSettingsManager::save() const {
    std::string data = serialize_settings(settings_);
    if (encryption_key_.has_value()) {
        data = encrypt_string_base64(data, *encryption_key_);
    }
    const auto path = file_path();
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error(std::format("Failed to write settings file '{}'.", path.string()));
    }
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
}

} // namespace orange::gui
