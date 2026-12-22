#include "orange/game_profile.hpp"

#include "orange/directories.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace orange {
namespace {

using Json = nlohmann::json;

std::string read_nullable_string(const Json& obj, const char* key) {
    const auto it = obj.find(key);
    if (it == obj.end() || it->is_null()) {
        return {};
    }
    return it->get<std::string>();
}

MandarinGameProfile parse_profile_json(std::string_view text) {
    const Json j = Json::parse(text);
    MandarinGameProfile profile;
    if (const auto meta_it = j.find("Meta"); meta_it != j.end() && meta_it->is_object()) {
        profile.meta.gp_type = read_nullable_string(*meta_it, "GpType");
        const std::string ver = read_nullable_string(*meta_it, "GpVersion");
        if (!ver.empty()) {
            profile.meta.gp_version = ver;
        }
    } else {
        profile.meta.gp_type.clear();
    }

    profile.game_title = read_nullable_string(j, "GameTitle");
    if (j.contains("Platform") && !j.at("Platform").is_null()) {
        profile.platform = static_cast<GamingPlatformEnum>(j.at("Platform").get<std::int32_t>());
    }
    profile.app_id = read_nullable_string(j, "AppId");
    profile.base64_gp_icon = read_nullable_string(j, "Base64GpIcon");
    if (j.contains("MandarinSeed") && !j.at("MandarinSeed").is_null()) {
        profile.mandarin_seed = j.at("MandarinSeed").get<std::uint64_t>();
    }
    if (j.contains("ParseVariant") && !j.at("ParseVariant").is_null()) {
        profile.parse_variant = j.at("ParseVariant").get<std::uint32_t>();
    }
    if (j.contains("MandarinFileFlavor") && !j.at("MandarinFileFlavor").is_null()) {
        profile.mandarin_file_flavor = static_cast<MandarinFileFlavor>(j.at("MandarinFileFlavor").get<std::uint32_t>());
    }
    return profile;
}

std::string serialize_profile_json(const MandarinGameProfile& profile) {
    Json j;
    j["Meta"] = {
        {"GpType", profile.meta.gp_type},
        {"GpVersion", profile.meta.gp_version},
    };
    j["GameTitle"] = profile.game_title;
    j["Platform"] = static_cast<std::int32_t>(profile.platform);
    j["AppId"] = profile.app_id;
    j["Base64GpIcon"] = profile.base64_gp_icon;
    j["MandarinSeed"] = profile.mandarin_seed;
    j["ParseVariant"] = profile.parse_variant;
    j["MandarinFileFlavor"] = static_cast<std::uint32_t>(profile.mandarin_file_flavor);
    return j.dump(2);
}

bool is_invalid_filename_char(char ch) noexcept {
    constexpr std::string_view INVALID = "<>:\"/\\|?*";
    const auto u = static_cast<unsigned char>(ch);
    return u < 32u || INVALID.find(ch) != std::string_view::npos;
}

} // namespace

GameProfileManager::GameProfileManager(std::filesystem::path default_directory) {
    if (default_directory.empty()) {
        default_directory_ = directories::profiles_dir();
    } else {
        default_directory_ = std::move(default_directory);
    }
}

void GameProfileManager::set_encryptor(std::string_view base64_key) {
    encryption_key_ = decode_aes256_key_base64(base64_key);
}

void GameProfileManager::set_current_profile_name(std::string_view name) {
    current_profile_name_ = sanitize_file_name(name);
}

std::filesystem::path GameProfileManager::directory() const {
    const std::filesystem::path dir = current_directory_.value_or(default_directory_);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

std::filesystem::path GameProfileManager::file_path() const {
    const std::string_view ext = encryption_key_.has_value() ? ENCRYPTED_EXTENSION : JSON_EXTENSION;
    return directory() / std::format("{}{}", current_profile_name_, ext);
}

void GameProfileManager::new_profile() {
    profile_ = MandarinGameProfile{};
    set_current_profile_name(NEW_PROFILE_NAME);
    current_directory_.reset();
}

void GameProfileManager::load(const std::filesystem::path& file_path) {
    if (!std::filesystem::exists(file_path)) {
        throw std::runtime_error(std::format("Game Profile file not found: '{}'.", file_path.string()));
    }
    std::ifstream in(file_path, std::ios::binary);
    if (!in) {
        throw std::runtime_error(std::format("Failed to open Game Profile file '{}'.", file_path.string()));
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    std::string data = ss.str();
    if (encryption_key_.has_value()) {
        data = decrypt_string_base64(data, *encryption_key_);
    }
    auto loaded = parse_profile_json(data);
    apply_loaded_profile(std::move(loaded), file_path.stem().string(), file_path.parent_path());
}

void GameProfileManager::load_from_string(std::string_view data, std::string_view profile_name) {
    std::string decoded;
    std::string_view json_text = data;
    if (encryption_key_.has_value()) {
        decoded = decrypt_string_base64(data, *encryption_key_);
        json_text = decoded;
    }
    auto loaded = parse_profile_json(json_text);
    apply_loaded_profile(std::move(loaded), profile_name, std::nullopt);
}

void GameProfileManager::apply_loaded_profile(
    MandarinGameProfile loaded, std::string_view profile_name, std::optional<std::filesystem::path> dir) {
    const MandarinGameProfile expected_default;
    if (loaded.meta.gp_type != expected_default.meta.gp_type) {
        throw std::runtime_error(std::format("Game Profile file type '{}' does not match expected type '{}'.",
            loaded.meta.gp_type, expected_default.meta.gp_type));
    }
    profile_ = std::move(loaded);
    set_current_profile_name(profile_name);
    current_directory_ = std::move(dir);
}

std::string GameProfileManager::prepare_data() const {
    std::string json_text = serialize_profile_json(profile_);
    if (!encryption_key_.has_value()) {
        return json_text;
    }
    return encrypt_string_base64(json_text, *encryption_key_);
}

void GameProfileManager::save(const std::optional<std::filesystem::path>& target_path) const {
    const std::string data = prepare_data();
    const std::filesystem::path path = target_path.value_or(file_path());
    if (path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        throw std::runtime_error(std::format("Failed to write Game Profile file '{}'.", path.string()));
    }
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    if (!out) {
        throw std::runtime_error(std::format("Failed to flush Game Profile file '{}'.", path.string()));
    }
}

std::string GameProfileManager::sanitize_file_name(std::string_view file_name) {
    std::string out;
    out.reserve(file_name.size());
    for (const char ch : file_name) {
        if (!is_invalid_filename_char(ch)) {
            out.push_back(ch);
        }
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    return out;
}

} // namespace orange
