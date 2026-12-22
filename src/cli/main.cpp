#include "orange/core.hpp"
#include "orange/directories.hpp"
#include "orange/embedded_profiles.hpp"
#include "orange/game_profile.hpp"
#include "orange/gaming_platform.hpp"
#include "orange/keychain.hpp"
#include "orange/logger.hpp"
#include "orange/progress.hpp"

#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view APP_NAME = "orange-juice-cli";
constexpr std::string_view BREAK_LINE = "---";

std::string current_user_name() {
#if defined(_WIN32)
    char* raw_name = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&raw_name, &len, "USERNAME") == 0 && raw_name != nullptr) {
        const std::unique_ptr<char, decltype(&std::free)> guard(raw_name, &std::free);
        return std::string(guard.get());
    }
#else
    if (const char* name = std::getenv("USER")) {
        return name;
    }
#endif
    return "user";
}

int current_local_hour() noexcept {
    const std::time_t now = std::time(nullptr);
    std::tm tm_buf{};
#if defined(_WIN32)
    localtime_s(&tm_buf, &now);
#else
    localtime_r(&now, &tm_buf);
#endif
    return tm_buf.tm_hour;
}

void print_header() {
    std::cout << std::format("~~* {} v{} by {} *~~\n{}\n", APP_NAME, ORANGE_APP_VERSION, ORANGE_APP_AUTHOR, BREAK_LINE);
}

void say_hello() {
    const int hour = current_local_hour();
    std::string_view tod = "Good evening";
    if (hour > 5 && hour < 12) {
        tod = "Good morning";
    } else if (hour >= 12 && hour < 18) {
        tod = "Good afternoon";
    }
    std::cout << std::format("{}, {}! \\(^-^)/\n{}\n", tod, current_user_name(), BREAK_LINE);
}

void say_goodbye() {
    const int hour = current_local_hour();
    std::string_view tod = "Good night";
    if (hour > 5 && hour < 12) {
        tod = "Have a great day";
    } else if (hour >= 12 && hour < 18) {
        tod = "Enjoy your afternoon";
    }
    std::cout << std::format("{}, {}! (^-^)\n{}\n", tod, current_user_name(), BREAK_LINE);
}

void wait_for_exit() {
    std::cout << "Press Enter to EXIT..." << std::flush;
    (void)std::cin.get();
}

std::map<std::string, std::string> read_arguments(int argc, char* argv[]) {
    std::map<std::string, std::string> args;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg.empty() || arg.front() != '-' || (arg.size() > 1u && arg[1] == '-')) {
            continue;
        }

        std::string value;
        if (i + 1 < argc) {
            const std::string_view next(argv[i + 1]);
            if (!next.empty() && (next.front() != '-' || (next.size() > 1u && next[1] == '-'))) {
                value = (next.size() > 1u && next[0] == '-' && next[1] == '-') ? std::string(next.substr(1))
                                                                               : std::string(next);
                ++i;
            }
        }
        args[std::string(arg)] = std::move(value);
    }
    return args;
}

std::string_view find_arg(const std::map<std::string, std::string>& args, const std::string& key) {
    const auto it = args.find(key);
    return it == args.end() ? std::string_view{} : std::string_view(it->second);
}

void print_help(const char* argv0) {
    const std::string exe_name = std::filesystem::path(argv0 != nullptr ? argv0 : APP_NAME).filename().string();
    const std::string input_path = (std::filesystem::path(".") / "InputDirectory").string();
    const std::string profile_path = (std::filesystem::path(".") / "game_profile.bin").string();
    constexpr std::string_view UID_IN = "76561197960265729";
    constexpr std::string_view UID_OUT = "76561197960265730";

    std::cout << std::format(
        "Usage: ./{} -m <mode> [options]\n\n"
        "Modes:\n"
        "  -m d  Decrypt SaveData files\n"
        "  -m e  Encrypt SaveData files\n"
        "  -m r  Re-sign SaveData files\n"
        "  -m b  Bruteforce User ID for the first file in the input directory\n\n"
        "Options:\n"
        "  -g <game_profile>       Path to a Game Profile file, or a built-in profile name\n"
        "  -p <path>               Path to folder containing SaveData files\n"
        "  -u <user_id>            User ID (used in decrypt/encrypt modes)\n"
        "  -uI <old_id>            Original User ID (used in re-sign mode)\n"
        "  -uO <new_id>            New User ID (used in re-sign mode)\n"
        "  -q                      Don't wait for user input to exit after operation completes (auto-close)\n"
        "  -h                      Show this help message\n\n"
        "Examples:\n"
        "  Decrypt:     ./{} -m d -g \"{}\" -p \"{}\" -u {}\n"
        "  Encrypt:     ./{} -m e -g \"{}\" -p \"{}\" -u {}\n"
        "  Re-sign:     ./{} -m r -g \"{}\" -p \"{}\" -uI {} -uO {}\n"
        "  Bruteforce:  ./{} -m b -g \"{}\" -p \"{}\"\n",
        exe_name, exe_name, profile_path, input_path, UID_IN, exe_name, profile_path, input_path, UID_OUT, exe_name,
        profile_path, input_path, UID_IN, UID_OUT, exe_name, profile_path, input_path);

    const auto built_in = orange::embedded_profiles();
    if (!built_in.empty()) {
        std::cout << "\nBuilt-in profiles:\n";
        for (const auto& profile : built_in) {
            std::cout << "  - " << profile.name << '\n';
        }
    }
}

std::filesystem::path validated_input_dir(const std::map<std::string, std::string>& args) {
    std::filesystem::path path(find_arg(args, "-p"));
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
        path = path.parent_path();
    }
    if (path.empty() || !std::filesystem::exists(path, ec) || !std::filesystem::is_directory(path, ec)) {
        throw std::runtime_error(
            std::format("The provided path '{}' is not a valid directory or does not exist.", path.string()));
    }
    return std::filesystem::path(orange::directories::trim_directory_separator(path.string()));
}

std::unique_ptr<orange::IGamingPlatform> load_profile_and_platform(
    const std::map<std::string, std::string>& args, orange::Core& core) {
    const std::string_view profile_path = find_arg(args, "-g");
    if (profile_path.empty()) {
        throw std::invalid_argument("Game Profile file is missing.");
    }
    orange::GameProfileManager manager;
    manager.set_encryptor(orange::keychain::GP_MAGIC);
    const std::filesystem::path path(profile_path);
    std::error_code ec;
    if (std::filesystem::exists(path, ec)) {
        manager.load(path);
    } else if (const auto embedded = orange::find_embedded_profile(profile_path); embedded.has_value()) {
        manager.load_from_string(embedded->data, embedded->name);
    } else {
        manager.load(path);
    }

    core.set_mandarin_file_flavor(manager.profile().mandarin_file_flavor);
    core.deencryptor().set_mandarin_seed(manager.profile().mandarin_seed);

    auto platform = orange::make_gaming_platform(manager.profile().platform);
    platform->set_app_id(manager.profile().app_id);
    platform->set_parse_variant(manager.profile().parse_variant);
    return platform;
}

} // namespace

int main(int argc, char* argv[]) {
    orange::SimpleLogger logger;
    logger.set_logged_app_name(std::string(APP_NAME));

    auto console_provider = std::make_shared<orange::ConsoleLogProvider>();
    logger.add_provider(console_provider);

    auto file_provider = std::make_shared<orange::FileLogProvider>(orange::directories::root_path(), 2u);
    try {
        file_provider->create_log_file();
        logger.add_provider(file_provider, true);
    } catch (const std::exception& ex) {
        std::cerr << "Warning: failed to initialize file logger: " << ex.what() << '\n';
    }

    orange::ProgressReporter progress([](std::string_view msg) { std::cout << msg << '\n'; }, nullptr);
    orange::Core core(logger, progress);

    print_header();
    say_hello();

    const auto args = read_arguments(argc, argv);
    const bool do_not_wait = args.contains("-q");
    int exit_code = EXIT_SUCCESS;

    try {
        if (args.empty() || args.contains("-h")) {
            print_help(argc > 0 ? argv[0] : nullptr);
        } else {
            const std::string_view mode = find_arg(args, "-m");
            const std::stop_source stop_source;

            if (mode == "decrypt" || mode == "d") {
                const std::string_view uid = find_arg(args, "-u");
                if (uid.empty()) {
                    throw std::invalid_argument("Input User ID is missing.");
                }
                const auto input_dir = validated_input_dir(args);
                auto platform = load_profile_and_platform(args, core);
                platform->set_user_id_input(std::string(uid));
                core.decrypt_files(input_dir, *platform, stop_source.get_token());
            } else if (mode == "encrypt" || mode == "e") {
                const std::string_view uid = find_arg(args, "-u");
                if (uid.empty()) {
                    throw std::invalid_argument("Output User ID is missing.");
                }
                const auto input_dir = validated_input_dir(args);
                auto platform = load_profile_and_platform(args, core);
                platform->set_user_id_output(std::string(uid));
                core.encrypt_files(input_dir, *platform, stop_source.get_token());
            } else if (mode == "resign" || mode == "r") {
                const std::string_view uid_in = find_arg(args, "-uI");
                const std::string_view uid_out = find_arg(args, "-uO");
                if (uid_in.empty()) {
                    throw std::invalid_argument("Input User ID is missing.");
                }
                if (uid_out.empty()) {
                    throw std::invalid_argument("Output User ID is missing.");
                }
                const auto input_dir = validated_input_dir(args);
                auto platform = load_profile_and_platform(args, core);
                platform->set_user_id_input(std::string(uid_in));
                platform->set_user_id_output(std::string(uid_out));
                core.resign_files(input_dir, *platform, stop_source.get_token());
            } else if (mode == "bruteforce" || mode == "b") {
                const auto input_dir = validated_input_dir(args);
                auto platform = load_profile_and_platform(args, core);
                (void)core.bruteforce_user_id(input_dir, *platform, stop_source.get_token());
            } else {
                throw std::invalid_argument(std::format("Unknown mode: '{}'.", mode));
            }
        }
    } catch (const std::exception& ex) {
        logger.log_critical(std::format("Fatal error: {}", ex.what()));
        exit_code = EXIT_FAILURE;
    } catch (...) {
        logger.log_critical("Unhandled unknown exception.");
        exit_code = EXIT_FAILURE;
    }

    logger.flush();
    std::cout << BREAK_LINE << '\n';
    say_goodbye();
    if (!do_not_wait) {
        wait_for_exit();
    }
    return exit_code;
}
