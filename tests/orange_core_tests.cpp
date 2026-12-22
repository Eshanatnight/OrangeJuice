#include <catch2/catch_test_macros.hpp>

#include "app_settings.hpp"
#include "orange/base64.hpp"
#include "orange/compression.hpp"
#include "orange/core.hpp"
#include "orange/crypto.hpp"
#include "orange/directories.hpp"
#include "orange/embedded_profiles.hpp"
#include "orange/game_profile.hpp"
#include "orange/gaming_platform.hpp"
#include "orange/keychain.hpp"
#include "orange/logger.hpp"
#include "orange/mandarin_deencryptor.hpp"
#include "orange/mandarin_file.hpp"
#include "orange/progress.hpp"
#include "orange/steam_epic_id.hpp"
#include "orange/urls.hpp"
#include "super_user_manager.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace orange;

constexpr std::string_view STEAM_ID = "76561197960265729";
constexpr std::string_view STEAM_ID_OTHER = "76561197960265730";
constexpr std::string_view EPIC_ID = "1234567890abcdef1234567890abcdef";

std::filesystem::path resource_path(std::string_view name) {
    return std::filesystem::path(ORANGE_TEST_RESOURCES_DIR) / name;
}

std::vector<std::uint8_t> read_binary(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    REQUIRE(in.is_open());
    const auto sz = in.tellg();
    REQUIRE(sz >= 0);
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(sz));
    in.seekg(0, std::ios::beg);
    if (!buf.empty()) {
        in.read(reinterpret_cast<char*>(buf.data()), sz);
        REQUIRE(in.good());
    }
    return buf;
}

std::string read_text(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.is_open());
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

struct TempDirGuard {
    std::filesystem::path path;

    explicit TempDirGuard(std::string_view tag) {
        const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path() / ("orange_test_" + std::string(tag) + "_" + std::to_string(now));
        std::filesystem::create_directories(path);
    }

    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    TempDirGuard(const TempDirGuard&) = delete;
    TempDirGuard& operator=(const TempDirGuard&) = delete;
    TempDirGuard(TempDirGuard&&) = delete;
    TempDirGuard& operator=(TempDirGuard&&) = delete;
};

struct FixtureCase {
    std::string_view variant;
    std::string_view profile_file;
    std::string_view encrypted_file;
    std::string_view user_id;
    GamingPlatformEnum platform;
    std::uint32_t parse_variant;
};

constexpr std::array<FixtureCase, 5> FIXTURES{{
    {"V1_STEAM", "profile-v1-steam.bin", "encrypted-v1-steam.bin", STEAM_ID, GamingPlatformEnum::Steam, 1},
    {"V2_STEAM", "profile-v2-steam.bin", "encrypted-v2-steam.bin", STEAM_ID, GamingPlatformEnum::Steam, 2},
    {"V3_STEAM", "profile-v3-steam.bin", "encrypted-v3-steam.bin", STEAM_ID, GamingPlatformEnum::Steam, 3},
    {"V1_EPIC", "profile-v1-epic.bin", "encrypted-v1-epic.bin", EPIC_ID, GamingPlatformEnum::Epic, 1},
    {"V2_EPIC", "profile-v2-epic.bin", "encrypted-v2-epic.bin", EPIC_ID, GamingPlatformEnum::Epic, 2},
}};

} // namespace

TEST_CASE("Empty directories do not throw", "[core]") {
    SimpleLogger logger;
    ProgressReporter reporter;
    Core core(logger, reporter);
    auto platform = make_gaming_platform(GamingPlatformEnum::Other);
    TempDirGuard temp("empty");

    REQUIRE_NOTHROW(core.decrypt_files(temp.path, *platform));
    REQUIRE_NOTHROW(core.encrypt_files(temp.path, *platform));
    REQUIRE_NOTHROW(core.resign_files(temp.path, *platform));
    REQUIRE_FALSE(core.bruteforce_user_id(temp.path, *platform));
}

TEST_CASE("Decrypt all fixture variants matches decrypted.bin", "[mandarin][fixtures]") {
    const auto expected = read_binary(resource_path("decrypted.bin"));

    for (const auto& fx : FIXTURES) {
        DYNAMIC_SECTION(fx.variant) {
            GameProfileManager gpm;
            gpm.set_encryptor(keychain::GP_MAGIC);
            gpm.load_from_string(read_text(resource_path(fx.profile_file)), "profile");
            REQUIRE(gpm.profile().platform == fx.platform);
            REQUIRE(gpm.profile().parse_variant == fx.parse_variant);

            MandarinDeencryptor deenc(gpm.profile().mandarin_seed);
            auto platform = make_gaming_platform(gpm.profile().platform);
            platform->set_app_id(gpm.profile().app_id);
            platform->set_parse_variant(gpm.profile().parse_variant);
            platform->set_user_id_input(std::string(fx.user_id));

            const auto encrypted = read_binary(resource_path(fx.encrypted_file));
            MandarinFile file(deenc, MandarinFileFlavor::Default);
            file.set_file_data(encrypted, true);
            REQUIRE(file.is_encrypted());

            file.decrypt_file(platform->get_parsed_user_id_input());
            REQUIRE(file.data() == expected);
        }
    }
}

TEST_CASE("Encrypt and decrypt round-trip for Default and Compressible flavors", "[mandarin][roundtrip]") {
    const auto expected = read_binary(resource_path("decrypted.bin"));
    GameProfileManager gpm;
    gpm.set_encryptor(keychain::GP_MAGIC);
    gpm.load_from_string(read_text(resource_path("profile-v1-steam.bin")), "profile");

    MandarinDeencryptor deenc(gpm.profile().mandarin_seed);
    auto platform = make_gaming_platform(gpm.profile().platform);
    platform->set_parse_variant(gpm.profile().parse_variant);
    platform->set_user_id_input(std::string(STEAM_ID));
    platform->set_user_id_output(std::string(STEAM_ID));

    for (const auto flavor : {MandarinFileFlavor::Default, MandarinFileFlavor::Compressible}) {
        DYNAMIC_SECTION((flavor == MandarinFileFlavor::Default ? "Default" : "Compressible")) {
            MandarinFile file(deenc, flavor);
            file.set_file_data(expected);
            REQUIRE_FALSE(file.is_encrypted());

            file.encrypt_file(platform->get_parsed_user_id_output());
            REQUIRE(file.is_encrypted());

            // Full serialized DSSS file round-trip including Murmur3 signature.
            const auto serialized = file.get_file_data();
            MandarinFile loaded(deenc, flavor);
            loaded.set_file_data(serialized, true);
            REQUIRE(loaded.is_encrypted());

            loaded.decrypt_file(platform->get_parsed_user_id_input());
            REQUIRE(loaded.data() == expected);
        }
    }
}

TEST_CASE("Bruteforce helper accepts valid ID and rejects wrong ID across all variants", "[bruteforce][fixtures]") {
    for (const auto& fx : FIXTURES) {
        DYNAMIC_SECTION(fx.variant) {
            GameProfileManager gpm;
            gpm.set_encryptor(keychain::GP_MAGIC);
            gpm.load_from_string(read_text(resource_path(fx.profile_file)), "profile");

            MandarinDeencryptor deenc(gpm.profile().mandarin_seed);
            auto platform = make_gaming_platform(gpm.profile().platform);
            platform->set_parse_variant(gpm.profile().parse_variant);

            const auto encrypted = read_binary(resource_path(fx.encrypted_file));
            MandarinFile file(deenc, MandarinFileFlavor::Default);
            file.set_file_data(encrypted, true);
            const auto [state, target_mask] = file.state_and_target_mask();

            const std::uint64_t valid_parsed = platform->parse_user_id(fx.user_id) + state;
            REQUIRE(MandarinDeencryptor::try_parsed_user_id(valid_parsed, target_mask));

            const std::uint64_t invalid_parsed = platform->parse_user_id(fx.user_id) + 1ull + state;
            REQUIRE_FALSE(MandarinDeencryptor::try_parsed_user_id(invalid_parsed, target_mask));
        }
    }
}

TEST_CASE("Core re-signs a real file and decrypts it with the new Steam ID", "[core][e2e]") {
    GameProfileManager gpm;
    gpm.set_encryptor(keychain::GP_MAGIC);
    gpm.load_from_string(read_text(resource_path("profile-v1-steam.bin")), "profile");

    TempDirGuard in_dir("resign_in");
    const auto src = resource_path("encrypted-v1-steam.bin");
    const auto dst = in_dir.path / "save.bin";
    std::filesystem::copy_file(src, dst);

    SimpleLogger logger;
    ProgressReporter reporter;
    Core core(logger, reporter);
    core.deencryptor().set_mandarin_seed(gpm.profile().mandarin_seed);
    core.set_mandarin_file_flavor(gpm.profile().mandarin_file_flavor);

    auto platform = make_gaming_platform(gpm.profile().platform);
    platform->set_parse_variant(gpm.profile().parse_variant);
    platform->set_user_id_input(std::string(STEAM_ID));
    platform->set_user_id_output(std::string(STEAM_ID_OTHER));

    core.resign_files(in_dir.path, *platform);

    // Find the newest resigned output folder created by Core.
    std::filesystem::path newest_file;
    std::filesystem::file_time_type newest_time{};
    for (const auto& entry : std::filesystem::directory_iterator(directories::output_dir())) {
        const auto candidate = entry.path() / std::string(STEAM_ID_OTHER) / "save.bin";
        if (std::filesystem::exists(candidate)) {
            const auto t = std::filesystem::last_write_time(candidate);
            if (newest_file.empty() || t > newest_time) {
                newest_file = candidate;
                newest_time = t;
            }
        }
    }
    REQUIRE_FALSE(newest_file.empty());

    const auto resigned = read_binary(newest_file);
    MandarinFile check(core.deencryptor(), MandarinFileFlavor::Default);
    check.set_file_data(resigned, true);
    REQUIRE(check.is_encrypted());

    platform->set_user_id_input(std::string(STEAM_ID_OTHER));
    check.decrypt_file(platform->get_parsed_user_id_input());
    REQUIRE(check.data() == read_binary(resource_path("decrypted.bin")));

    std::error_code ec;
    std::filesystem::remove_all(newest_file.parent_path().parent_path(), ec);
}

TEST_CASE("Base64 encode/decode round-trip and validation", "[base64]") {
    const std::string sample = "OrangeJuice C++20!";
    const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(sample.data()), sample.size());
    const std::string encoded = base64_encode(bytes);
    const auto decoded = base64_decode(encoded);
    REQUIRE(decoded.has_value());
    REQUIRE(std::string(reinterpret_cast<const char*>(decoded->data()), decoded->size()) == sample);

    // Whitespace tolerance matching .NET
    const auto with_ws = base64_decode(" " + encoded.substr(0, 4) + "\r\n" + encoded.substr(4) + " ");
    REQUIRE(with_ws == decoded);

    // Invalid cases
    REQUIRE_FALSE(base64_decode("abc").has_value());
    REQUIRE_FALSE(base64_decode("****").has_value());
    REQUIRE_FALSE(base64_decode("AA=A").has_value());
    REQUIRE_FALSE(base64_decode("A===").has_value());
}

TEST_CASE("AES-256-CBC container round-trip and tamper rejection", "[crypto]") {
    const auto key = decode_aes256_key_base64(keychain::GP_MAGIC);

    // Small payload (stays uncompressed)
    const std::string small = "hi";
    const auto enc_small = encrypt_string_base64(small, key);
    REQUIRE(decrypt_string_base64(enc_small, key) == small);

    // Repetitive payload (triggers Brotli compression)
    const std::string big(2048, 'M');
    const auto enc_big_raw = encrypt_container(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(big.data()), big.size()), key);
    const auto dec_big = decrypt_container(enc_big_raw, key);
    REQUIRE(std::string(reinterpret_cast<const char*>(dec_big.data()), dec_big.size()) == big);

    // Tampered signature must fail
    auto tampered = enc_big_raw;
    tampered.back() ^= 0x01u;
    REQUIRE_THROWS(decrypt_container(tampered, key));

    // Truncated container must fail
    REQUIRE_THROWS(decrypt_container(std::span<const std::uint8_t>(enc_big_raw).first(10), key));

    // Wrong key must fail
    auto wrong_key = key;
    wrong_key[0] ^= 0xFFu;
    REQUIRE_THROWS(decrypt_container(enc_big_raw, wrong_key));
}

TEST_CASE("GameProfileManager encrypted round-trip and validation", "[profile]") {
    TempDirGuard temp("profile");
    GameProfileManager writer(temp.path);
    writer.set_encryptor(keychain::GP_MAGIC);
    writer.new_profile();
    writer.set_current_profile_name("Bad:Name*Test?.");
    REQUIRE(writer.current_profile_name() == "BadNameTest");

    auto& p = writer.mutable_profile();
    p.game_title = "Test Game";
    p.platform = GamingPlatformEnum::Steam;
    p.app_id = "12345";
    p.mandarin_seed = 0xDEADBEEFCAFEBABEull;
    p.parse_variant = 3;
    p.mandarin_file_flavor = MandarinFileFlavor::Compressible;
    writer.save();

    GameProfileManager reader(temp.path);
    reader.set_encryptor(keychain::GP_MAGIC);
    reader.load(writer.file_path());
    REQUIRE(reader.profile() == writer.profile());

    // Mismatched GpType must throw
    GameProfileManager bad_type;
    const std::string wrong_json = R"({"Meta":{"GpType":"Other","GpVersion":"1.0.0.0"}})";
    REQUIRE_THROWS(bad_type.load_from_string(wrong_json, "bad"));
}

TEST_CASE("AppSettingsManager encrypted round-trip", "[settings]") {
    TempDirGuard temp("settings");
    gui::AppSettingsManager writer(temp.path);
    writer.set_encryptor(keychain::SETTINGS_MAGIC);
    writer.settings().user_id_input = "76561197960265729";
    writer.settings().user_id_output = "76561197960265730";
    writer.settings().is_su = true;
    writer.save();

    gui::AppSettingsManager reader(temp.path);
    reader.set_encryptor(keychain::SETTINGS_MAGIC);
    reader.load();
    REQUIRE(reader.settings() == writer.settings());

    TempDirGuard empty("settings_empty");
    gui::AppSettingsManager missing(empty.path);
    missing.set_encryptor(keychain::SETTINGS_MAGIC);
    REQUIRE_THROWS(missing.load());
}

TEST_CASE("SteamId and EpicId parsing", "[ids]") {
    SteamId s;
    REQUIRE(s.set(STEAM_ID));
    REQUIRE(s.steam_id64() == 76561197960265729ull);
    REQUIRE(s.account_id() == 1u);
    REQUIRE(s.steam2_id() == "STEAM_1:1:0");
    REQUIRE(s.steam3_id() == "[U:1:1]");

    SteamId s2;
    REQUIRE(s2.set("STEAM_1:1:11101"));
    REQUIRE(s2.account_id() == 22203u);

    SteamId s3;
    REQUIRE(s3.set("[U:1:22203]"));
    REQUIRE(s3.account_id() == 22203u);

    SteamId s_hex;
    REQUIRE(s_hex.set("steam:0110000100000001"));
    REQUIRE(s_hex.steam_id64() == 76561197960265729ull);

    REQUIRE_FALSE(s.set(""));
    REQUIRE_FALSE(s.set("not-a-steam-id"));

    EpicId epic;
    REQUIRE(epic.try_set("  1234567890abcdef1234567890abcdef  "));
    REQUIRE(epic.account_id() == EPIC_ID);
    const auto wide = epic.wide_string_le();
    REQUIRE(wide[0] == static_cast<std::uint8_t>('1'));
    REQUIRE(wide[1] == 0u);
    REQUIRE_FALSE(epic.try_set("short"));
    REQUIRE_FALSE(epic.try_set("1234567890abcdef1234567890abcdeg"));
}

TEST_CASE("Slice checksum handles all length boundaries", "[mandarin][checksum]") {
    std::set<std::uint64_t> seen;
    for (const std::size_t len : {0u, 1u, 3u, 4u, 7u, 8u, 16u, 17u, 32u, 33u, 64u, 65u, 128u}) {
        std::vector<std::uint8_t> buf(len);
        for (std::size_t i = 0; i < len; ++i) {
            buf[i] = static_cast<std::uint8_t>((i * 37u + 13u) & 0xFFu);
        }
        const std::uint64_t c1 = MandarinDeencryptor::calculate_slice_data_checksum(buf);
        const std::uint64_t c2 = MandarinDeencryptor::calculate_slice_data_checksum(buf);
        REQUIRE(c1 == c2);
        REQUIRE(seen.insert(c1).second);
    }
}

TEST_CASE("MandarinFile rejects corrupted headers and URLs reject non-http schemes", "[validation]") {
    MandarinDeencryptor deenc(0);
    MandarinFile file(deenc, MandarinFileFlavor::Default);
    const std::array<std::uint8_t, 16> garbage{};
    file.set_file_data(garbage, true);
    REQUIRE_FALSE(file.is_encrypted());

    REQUIRE_THROWS(urls::open_url("file:///etc/passwd"));
    REQUIRE_THROWS(urls::open_url("javascript:alert(1)"));
}

TEST_CASE("SuperUserManager unlocks after rapid triple click only", "[gui]") {
    using Clock = gui::SuperUserManager::Clock;
    const auto t0 = Clock::now();

    gui::SuperUserManager su(std::chrono::milliseconds(500), 3);
    REQUIRE_FALSE(su.register_click(t0));
    REQUIRE_FALSE(su.register_click(t0 + std::chrono::milliseconds(100)));
    // Slow gap resets counter
    REQUIRE_FALSE(su.register_click(t0 + std::chrono::milliseconds(900)));
    REQUIRE_FALSE(su.is_super_user());
    REQUIRE_FALSE(su.register_click(t0 + std::chrono::milliseconds(1000)));
    REQUIRE(su.register_click(t0 + std::chrono::milliseconds(1100)));
    REQUIRE(su.is_super_user());
    REQUIRE_FALSE(su.register_click(t0 + std::chrono::milliseconds(1150)));
}

TEST_CASE("FileLogProvider writes CSV entries and rotates old logs", "[logger]") {
    TempDirGuard temp("logs");
    FileLogProvider provider(temp.path, 2u);
    provider.create_log_file();
    LogEntry e;
    e.level = LogSeverity::Info;
    e.group = "G1";
    e.message = "Hello, \"world\"";
    provider.log(e);
    provider.flush();

    const std::string csv = read_text(provider.current_log_file_path());
    REQUIRE(csv.find("Timestamp,LogLevel,Group,Message") != std::string::npos);
    REQUIRE(csv.find("\"Hello, \"\"world\"\"\"") != std::string::npos);

    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    provider.create_log_file();
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    provider.create_log_file();
    REQUIRE(provider.log_file_list().size() == 2u);
}

TEST_CASE("Compression helpers round-trip and enforce output cap", "[compression]") {
    const std::string text(4096, 'Z');
    const std::span<const std::uint8_t> bytes(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());

    const auto def = deflate_compress_raw(bytes);
    REQUIRE(def.size() < bytes.size());
    REQUIRE(deflate_decompress_raw(def) == std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    REQUIRE_THROWS(deflate_decompress_raw(def, 16u));

    const auto br = brotli_compress(bytes);
    REQUIRE(br.size() < bytes.size());
    REQUIRE(brotli_decompress(br) == std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    REQUIRE_THROWS(brotli_decompress(br, 16u));
}

TEST_CASE("Embedded game profiles decrypt and validate", "[profiles][embedded]") {
    const auto profiles = embedded_profiles();
    REQUIRE(profiles.size() == 13u);

    GameProfileManager manager;
    manager.set_encryptor(keychain::GP_MAGIC);
    for (const auto& entry : profiles) {
        INFO("profile=" << entry.name);
        REQUIRE_NOTHROW(manager.load_from_string(entry.data, entry.name));
        REQUIRE(manager.profile().meta.gp_type == "MandarinDSSS");
        REQUIRE_FALSE(manager.profile().game_title.empty());
    }

    const auto dd2 = find_embedded_profile("Dragon's Dogma 2 v1");
    REQUIRE(dd2.has_value());
    REQUIRE(find_embedded_profile("Dragon's Dogma 2 v1.bin").has_value());
    const auto onimusha_epic = find_embedded_profile("Onimusha Way of the Sword [EPIC] v1");
    REQUIRE(onimusha_epic.has_value());
    REQUIRE_FALSE(find_embedded_profile("No Such Game v99").has_value());
}
