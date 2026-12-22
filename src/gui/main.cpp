#include "app_settings.hpp"
#include "app_window.hpp"
#include "file_dialogs.hpp"
#include "icon_font.hpp"
#include "image_texture.hpp"
#include "orange/base64.hpp"
#include "orange/core.hpp"
#include "orange/directories.hpp"
#include "orange/embedded_profiles.hpp"
#include "orange/game_profile.hpp"
#include "orange/gaming_platform.hpp"
#include "orange/keychain.hpp"
#include "orange/logger.hpp"
#include "orange/progress.hpp"
#include "orange/urls.hpp"
#include "sound_player.hpp"
#include "super_user_manager.hpp"

#include <GLFW/glfw3.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using namespace orange;
using namespace orange::gui;

constexpr std::string_view APP_TITLE = "OrangeJuice";
constexpr std::size_t PATH_BUF_SIZE = 1024;
constexpr std::size_t ID_BUF_SIZE = 128;

void copy_to_buffer(std::span<char> buf, std::string_view text) noexcept {
    if (buf.empty()) {
        return;
    }
    const std::size_t count = std::min(buf.size() - 1u, text.size());
    std::memcpy(buf.data(), text.data(), count);
    buf[count] = '\0';
}

bool is_valid_hex_id(std::string_view text) noexcept {
    if (text.empty()) {
        return false;
    }
    return std::all_of(
        text.begin(), text.end(), [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; });
}

struct ProfileEntry {
    std::string label;
    std::filesystem::path file_path;
    std::string_view embedded_data;

    bool operator==(const ProfileEntry&) const = default;
};

struct SharedStatus {
    std::mutex mutex;
    std::string text = "Ready";
    int progress = 100;
    bool busy = false;
    bool abort_allowed = false;
    bool job_finished = false;
    bool job_canceled = false;
    std::string discovered_user_id;
};

class OrangeJuiceApp {
public:
    OrangeJuiceApp()
        : window_(AppWindowConfig{
              .title = std::string(APP_TITLE),
              .width = 760,
              .height = 370,
              .min_width = 700,
              .min_height = 340,
              .resizable = false,
              .icon_font_path = AppWindow::resolve_asset(
                  "IconFont.otf", std::filesystem::path(ORANGE_GUI_ASSETS_DIR) / "IconFont.otf"),
          }),
          logo_path_(
              AppWindow::resolve_asset("AppLogo.png", std::filesystem::path(ORANGE_GUI_ASSETS_DIR) / "AppLogo.png")),
          wav_path_(AppWindow::resolve_asset(
              "typewriter-machine.wav", std::filesystem::path(ORANGE_GUI_ASSETS_DIR) / "typewriter-machine.wav")),
          progress_reporter_(
              [this](std::string_view msg) {
                  std::lock_guard<std::mutex> lock(status_.mutex);
                  status_.text.assign(msg);
              },
              [this](int value) {
                  std::lock_guard<std::mutex> lock(status_.mutex);
                  status_.progress = value;
              }),
          core_(logger_, progress_reporter_), platform_(make_gaming_platform(GamingPlatformEnum::Other)) {
        logger_.set_logged_app_name(std::string(APP_TITLE));
        auto status_provider =
            std::make_shared<CallbackLogProvider>([this](const std::string& msg) { progress_reporter_.report(msg); });
        logger_.add_provider(status_provider);

        auto file_provider = std::make_shared<FileLogProvider>(directories::root_path(), 2u);
        try {
            file_provider->create_log_file();
            logger_.add_provider(file_provider, true);
        } catch (const std::exception& ex) {
            progress_reporter_.report(std::format("Log init warning: {}", ex.what()));
        }

        profile_manager_.set_encryptor(keychain::GP_MAGIC);
        settings_manager_.set_encryptor(keychain::SETTINGS_MAGIC);
        try {
            settings_manager_.load();
        } catch (const std::exception&) {
            // Missing or unreadable settings fall back to defaults.
        }
        copy_to_buffer(user_id_in_buf_, settings_manager_.settings().user_id_input);
        copy_to_buffer(user_id_out_buf_, settings_manager_.settings().user_id_output);
        super_user_.set_super_user(settings_manager_.settings().is_su);

        const std::string default_input = directories::trim_directory_separator(directories::root_path().string());
        copy_to_buffer(input_path_buf_, default_input);

        (void)logo_tex_.load_from_file(logo_path_);
        refresh_profiles();

        window_.set_drop_callback([this](const std::vector<std::filesystem::path>& paths) {
            if (!paths.empty()) {
                apply_input_path(paths.front().string());
            }
        });
        progress_reporter_.report("Ready", 100);
    }

    ~OrangeJuiceApp() {
        stop_source_.request_stop();
        worker_ = std::jthread{};

        settings_manager_.settings().user_id_input = user_id_in_buf_.data();
        settings_manager_.settings().user_id_output = user_id_out_buf_.data();
        settings_manager_.settings().is_su = super_user_.is_super_user();
        try {
            settings_manager_.save();
        } catch (const std::exception& ex) {
            logger_.log_warning(std::format("Failed to save settings: {}", ex.what()));
        }
        logger_.flush();
    }

    OrangeJuiceApp(const OrangeJuiceApp&) = delete;
    OrangeJuiceApp& operator=(const OrangeJuiceApp&) = delete;
    OrangeJuiceApp(OrangeJuiceApp&&) = delete;
    OrangeJuiceApp& operator=(OrangeJuiceApp&&) = delete;

    void run() {
        while (!window_.should_close()) {
            poll_profiles();
            consume_finished_job();

            window_.begin_frame();
            handle_shortcuts();
            render_ui();
            window_.end_frame();
        }
    }

private:
    void handle_shortcuts() {
        const ImGuiIO& io = ImGui::GetIO();
        if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_J, false)) {
            window_.set_resizable(!window_.resizable());
            progress_reporter_.report(window_.resizable() ? "Window resizing unlocked." : "Window resizing locked.");
        }
    }

    void poll_profiles() {
        const auto now = std::chrono::steady_clock::now();
        if (now - last_profile_poll_ < std::chrono::seconds(1)) {
            return;
        }
        last_profile_poll_ = now;
        refresh_profiles();
    }

    void refresh_profiles() {
        std::vector<ProfileEntry> found;
        for (const auto& embedded : embedded_profiles()) {
            found.push_back(ProfileEntry{
                .label = std::string(embedded.name),
                .file_path = {},
                .embedded_data = embedded.data,
            });
        }

        std::error_code ec;
        const auto& dir = directories::profiles_dir();
        if (std::filesystem::exists(dir, ec) && std::filesystem::is_directory(dir, ec)) {
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                if (ec) {
                    break;
                }
                if (!entry.is_regular_file(ec) || entry.path().extension() != GameProfileManager::ENCRYPTED_EXTENSION) {
                    continue;
                }
                const std::string label = entry.path().stem().string();
                const auto it = std::find_if(
                    found.begin(), found.end(), [&](const ProfileEntry& item) { return item.label == label; });
                if (it != found.end()) {
                    it->file_path = entry.path();
                    it->embedded_data = {};
                } else {
                    found.push_back(ProfileEntry{
                        .label = label,
                        .file_path = entry.path(),
                        .embedded_data = {},
                    });
                }
            }
        }
        std::sort(
            found.begin(), found.end(), [](const ProfileEntry& a, const ProfileEntry& b) { return a.label < b.label; });

        if (found == profile_entries_) {
            return;
        }

        const std::string prev_label =
            (selected_profile_idx_ >= 0 && static_cast<std::size_t>(selected_profile_idx_) < profile_entries_.size())
            ? profile_entries_[static_cast<std::size_t>(selected_profile_idx_)].label
            : std::string{};
        profile_entries_ = std::move(found);
        selected_profile_idx_ = -1;
        if (!prev_label.empty()) {
            for (std::size_t i = 0; i < profile_entries_.size(); ++i) {
                if (profile_entries_[i].label == prev_label) {
                    selected_profile_idx_ = static_cast<int>(i);
                    break;
                }
            }
        }
    }

    void load_selected_profile(int index) {
        selected_profile_idx_ = index;
        if (index < 0 || static_cast<std::size_t>(index) >= profile_entries_.size()) {
            return;
        }
        const auto& entry = profile_entries_[static_cast<std::size_t>(index)];
        try {
            if (!entry.file_path.empty()) {
                profile_manager_.load(entry.file_path);
            } else {
                profile_manager_.load_from_string(entry.embedded_data, entry.label);
            }
            const auto& p = profile_manager_.profile();
            app_id_tooltip_ = std::format("App ID: {}", p.app_id.empty() ? "0" : p.app_id);
            core_.set_mandarin_file_flavor(p.mandarin_file_flavor);
            core_.deencryptor().set_mandarin_seed(p.mandarin_seed);
            platform_ = make_gaming_platform(p.platform);
            platform_->set_app_id(p.app_id.empty() ? "0" : p.app_id);
            platform_->set_parse_variant(p.parse_variant);

            if (!p.base64_gp_icon.empty()) {
                if (const auto bytes = base64_decode(p.base64_gp_icon); bytes.has_value()) {
                    (void)profile_icon_tex_.load_from_memory(*bytes);
                } else {
                    profile_icon_tex_.reset();
                }
            } else {
                profile_icon_tex_.reset();
            }
            progress_reporter_.report("GameProfile loaded.");
        } catch (const std::exception& ex) {
            profile_icon_tex_.reset();
            app_id_tooltip_.clear();
            progress_reporter_.report(std::format("Invalid GameProfile: {}", ex.what()));
        }
    }

    void apply_input_path(std::string_view raw_path) {
        std::filesystem::path p(raw_path);
        std::error_code ec;
        if (std::filesystem::is_regular_file(p, ec)) {
            copy_to_buffer(input_path_buf_, p.parent_path().string());
            progress_reporter_.report("Input Folder Path is valid.");
            return;
        }
        if (std::filesystem::is_directory(p, ec)) {
            copy_to_buffer(input_path_buf_, directories::trim_directory_separator(p.string()));
            progress_reporter_.report("Input Folder Path is valid.");
            return;
        }
        progress_reporter_.report("Invalid Input Folder Path!");
        copy_to_buffer(input_path_buf_, "");
    }

    enum class JobKind { Decrypt, Encrypt, Resign, Bruteforce };

    void start_job(JobKind kind) {
        {
            std::lock_guard<std::mutex> lock(status_.mutex);
            if (status_.busy) {
                return;
            }
            status_.busy = true;
            status_.abort_allowed = true;
            status_.job_finished = false;
            status_.job_canceled = false;
            status_.discovered_user_id.clear();
            status_.progress = 0;
        }

        const std::filesystem::path input_dir(input_path_buf_.data());
        const auto& p = profile_manager_.profile();
        const std::string uid_in = user_id_in_buf_.data();
        const std::string uid_out = user_id_out_buf_.data();
        const std::uint64_t seed = core_.deencryptor().mandarin_seed();
        const MandarinFileFlavor flavor = core_.mandarin_file_flavor();
        const GamingPlatformEnum plat_enum = p.platform;
        const std::uint32_t variant = p.parse_variant;
        const std::string app_id = p.app_id;

        stop_source_ = std::stop_source{};
        const std::stop_token token = stop_source_.get_token();

        worker_ =
            std::jthread([this, kind, input_dir, uid_in, uid_out, seed, flavor, plat_enum, variant, app_id, token]() {
                Core local_core(logger_, progress_reporter_);
                local_core.deencryptor().set_mandarin_seed(seed);
                local_core.set_mandarin_file_flavor(flavor);

                auto local_platform = make_gaming_platform(plat_enum);
                local_platform->set_app_id(app_id);
                local_platform->set_parse_variant(variant);
                local_platform->set_user_id_input(uid_in);
                local_platform->set_user_id_output(uid_out);

                std::string found_uid;
                try {
                    switch (kind) {
                    case JobKind::Decrypt:
                        local_core.decrypt_files(input_dir, *local_platform, token);
                        break;
                    case JobKind::Encrypt:
                        local_core.encrypt_files(input_dir, *local_platform, token);
                        break;
                    case JobKind::Resign:
                        local_core.resign_files(input_dir, *local_platform, token);
                        break;
                    case JobKind::Bruteforce:
                        if (local_core.bruteforce_user_id(input_dir, *local_platform, token)) {
                            found_uid = std::string(local_platform->user_id_input());
                        }
                        break;
                    }
                } catch (const std::exception& ex) {
                    logger_.log_error(ex.what());
                }

                logger_.flush();
                std::lock_guard<std::mutex> lock(status_.mutex);
                status_.busy = false;
                status_.abort_allowed = false;
                status_.job_finished = true;
                status_.job_canceled = token.stop_requested();
                status_.discovered_user_id = std::move(found_uid);
            });
    }

    void consume_finished_job() {
        bool finished = false;
        bool canceled = false;
        std::string found_uid;
        {
            std::lock_guard<std::mutex> lock(status_.mutex);
            if (!status_.job_finished) {
                return;
            }
            finished = true;
            canceled = status_.job_canceled;
            found_uid = std::move(status_.discovered_user_id);
            status_.job_finished = false;
        }
        if (finished) {
            if (!found_uid.empty()) {
                copy_to_buffer(user_id_in_buf_, found_uid);
            }
            if (canceled) {
                sound_.play_beep();
            } else {
                sound_.play_wav(wav_path_);
            }
        }
    }

    void render_ui() {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        constexpr ImGuiWindowFlags ROOT_FLAGS =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings;

        ImGui::Begin("##MainRoot", nullptr, ROOT_FLAGS);

        std::string status_text;
        int progress_value = 0;
        bool busy = false;
        bool abort_allowed = false;
        {
            std::lock_guard<std::mutex> lock(status_.mutex);
            status_text = status_.text;
            progress_value = status_.progress;
            busy = status_.busy;
            abort_allowed = status_.abort_allowed;
        }

        const bool in_valid = is_valid_hex_id(user_id_in_buf_.data());
        const bool out_valid = is_valid_hex_id(user_id_out_buf_.data());
        const bool has_profile = selected_profile_idx_ >= 0;
        const bool can_submit = has_profile && in_valid && out_valid && !busy;

        const float status_bar_height = 50.0f;
        const float content_height = std::max(100.0f, ImGui::GetContentRegionAvail().y - status_bar_height);

        if (ImGui::BeginTable("##Layout", 2, ImGuiTableFlags_None, ImVec2(0.0f, content_height))) {
            ImGui::TableSetupColumn("##Left", ImGuiTableColumnFlags_WidthStretch, 1.0f);
            ImGui::TableSetupColumn("##Right", ImGuiTableColumnFlags_WidthFixed, 175.0f);
            ImGui::TableNextRow();

            // Left pane
            ImGui::TableSetColumnIndex(0);
            ImGui::BeginDisabled(busy);

            ImGui::TextUnformatted("Game Profile");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 42.0f);
            const std::string preview = (selected_profile_idx_ >= 0 &&
                                            static_cast<std::size_t>(selected_profile_idx_) < profile_entries_.size())
                ? profile_entries_[static_cast<std::size_t>(selected_profile_idx_)].label
                : std::string("Select a Game Profile...");
            if (ImGui::BeginCombo("##GameProfile", preview.c_str())) {
                for (int i = 0; i < static_cast<int>(profile_entries_.size()); ++i) {
                    const bool is_sel = (selected_profile_idx_ == i);
                    const std::string& label = profile_entries_[static_cast<std::size_t>(i)].label;
                    if (ImGui::Selectable(label.c_str(), is_sel)) {
                        load_selected_profile(i);
                    }
                    if (is_sel) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine();
            if (ImGui::Button(icons::FOLDER_SYMLINK, ImVec2(34.0f, 0.0f))) {
                try {
                    directories::open_directory(directories::profiles_dir());
                } catch (const std::exception& ex) {
                    progress_reporter_.report(ex.what());
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Open the Profiles Directory");
            }

            ImGui::Spacing();
            ImGui::TextUnformatted("Input Folder Path");
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 80.0f);
            if (ImGui::InputText("##InputPath", input_path_buf_.data(), input_path_buf_.size(),
                    ImGuiInputTextFlags_EnterReturnsTrue)) {
                apply_input_path(input_path_buf_.data());
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                apply_input_path(input_path_buf_.data());
            }
            ImGui::SameLine();
            if (ImGui::Button(icons::FOLDER, ImVec2(34.0f, 0.0f))) {
                if (const auto picked = pick_folder_dialog(std::filesystem::path(input_path_buf_.data()));
                    picked.has_value()) {
                    apply_input_path(picked->string());
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Select Input Folder");
            }
            ImGui::SameLine();
            if (ImGui::Button(icons::IMPORT, ImVec2(34.0f, 0.0f))) {
                constexpr std::array<DialogFilter, 1> FILTERS{{{"All Files", "*"}}};
                if (const auto picked = open_file_dialog(FILTERS, std::filesystem::path(input_path_buf_.data()));
                    picked.has_value()) {
                    apply_input_path(picked->string());
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Select a File inside Input Folder");
            }

            ImGui::Spacing();
            if (ImGui::BeginTable("##UserIds", 3, ImGuiTableFlags_None)) {
                ImGui::TableSetupColumn("##UidIn", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("##Swap", ImGuiTableColumnFlags_WidthFixed, 42.0f);
                ImGui::TableSetupColumn("##UidOut", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableNextRow();

                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted("User ID (INPUT)");
                if (super_user_.is_super_user()) {
                    ImGui::SameLine();
                    if (ImGui::SmallButton(icons::KEY)) {
                        start_job(JobKind::Bruteforce);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Brute-force UserID");
                    }
                }
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::InputText("##UserIdIn", user_id_in_buf_.data(), user_id_in_buf_.size());
                if (!in_valid) {
                    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Hex digits only");
                }

                ImGui::TableSetColumnIndex(1);
                ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight() + 2.0f));
                if (ImGui::Button(icons::INTERCHANGE, ImVec2(34.0f, 0.0f))) {
                    std::swap(user_id_in_buf_, user_id_out_buf_);
                    progress_reporter_.report("User IDs have been swapped.");
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Interchange");
                }

                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted("User ID (OUTPUT)");
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::InputText("##UserIdOut", user_id_out_buf_.data(), user_id_out_buf_.size());
                if (!out_valid) {
                    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Hex digits only");
                }
                ImGui::EndTable();
            }

            ImGui::EndDisabled();

            ImGui::Spacing();
            ImGui::Spacing();
            if (super_user_.is_super_user()) {
                ImGui::BeginDisabled(!can_submit);
                if (ImGui::Button(std::format("{} Decrypt All", icons::DECRYPT).c_str())) {
                    start_job(JobKind::Decrypt);
                }
                ImGui::SameLine();
                if (ImGui::Button(std::format("{} Encrypt All", icons::ENCRYPT).c_str())) {
                    start_job(JobKind::Encrypt);
                }
                ImGui::EndDisabled();
                ImGui::SameLine();
            }

            if (abort_allowed) {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.75f, 0.22f, 0.22f, 1.0f));
                if (ImGui::Button(std::format("{} Abort", icons::X_CIRCLE).c_str())) {
                    stop_source_.request_stop();
                }
                ImGui::PopStyleColor();
                ImGui::SameLine();
            }

            ImGui::BeginDisabled(!can_submit);
            if (ImGui::Button(std::format("{} Re-sign All", icons::RESIGN).c_str())) {
                start_job(JobKind::Resign);
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (ImGui::Button(std::format("{}##OpenOut", icons::FOLDER_SYMLINK).c_str(), ImVec2(34.0f, 0.0f))) {
                try {
                    directories::open_directory(directories::output_dir());
                } catch (const std::exception& ex) {
                    progress_reporter_.report(ex.what());
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Open the Output Directory");
            }

            // Right pane
            ImGui::TableSetColumnIndex(1);
            if (logo_tex_.valid()) {
                const float avail_w = ImGui::GetContentRegionAvail().x;
                const float logo_h = 200.0f;
                const float aspect = static_cast<float>(logo_tex_.width()) / static_cast<float>(logo_tex_.height());
                const float logo_w = std::min(avail_w, logo_h * aspect);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail_w - logo_w) * 0.5f);
                ImGui::Image(static_cast<ImTextureID>(logo_tex_.id()), ImVec2(logo_w, logo_w / aspect));
            }

            if (profile_icon_tex_.valid()) {
                if (ImGui::ImageButton(
                        "##ProfileIcon", static_cast<ImTextureID>(profile_icon_tex_.id()), ImVec2(36.0f, 36.0f))) {
                    try {
                        platform_->open_store_product_page();
                    } catch (const std::exception& ex) {
                        progress_reporter_.report(ex.what());
                    }
                }
                if (ImGui::IsItemHovered() && !app_id_tooltip_.empty()) {
                    ImGui::SetTooltip("%s", app_id_tooltip_.c_str());
                }
            }

            ImGui::SetCursorPosY(content_height - 46.0f);
            ImGui::BeginGroup();
            const std::string version_label = std::format("v{}", ORANGE_APP_VERSION);
            ImGui::TextUnformatted(version_label.c_str());
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                if (super_user_.register_click()) {
                    progress_reporter_.report("You're a SuperUser now!");
                    sound_.play_beep();
                }
            }
            const std::string author_label = std::format("by {}", ORANGE_APP_AUTHOR);
            ImGui::TextUnformatted(author_label.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::SetTooltip("Visit GitHub");
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                try {
                    urls::open_authors_github();
                } catch (const std::exception& ex) {
                    progress_reporter_.report(ex.what());
                }
            }
            ImGui::EndGroup();
            ImGui::SameLine();
            if (ImGui::Button(icons::GITHUB, ImVec2(36.0f, 36.0f))) {
                try {
                    urls::open_projects_repo();
                } catch (const std::exception& ex) {
                    progress_reporter_.report(ex.what());
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Visit Project's Repo");
            }

            ImGui::EndTable();
        }

        // Status Bar
        ImGui::Separator();
        const float frac = busy ? -1.0f * static_cast<float>(ImGui::GetTime())
                                : static_cast<float>(std::clamp(progress_value, 0, 100)) / 100.0f;
        ImGui::ProgressBar(frac, ImVec2(-FLT_MIN, 8.0f), "");
        ImGui::TextUnformatted(status_text.c_str());

        ImGui::End();
    }

    AppWindow window_;
    std::filesystem::path logo_path_;
    std::filesystem::path wav_path_;
    ImageTexture logo_tex_;
    ImageTexture profile_icon_tex_;
    SoundPlayer sound_;

    SharedStatus status_;
    SimpleLogger logger_;
    ProgressReporter progress_reporter_;
    Core core_;
    GameProfileManager profile_manager_;
    AppSettingsManager settings_manager_;
    SuperUserManager super_user_;
    std::unique_ptr<IGamingPlatform> platform_;

    std::vector<ProfileEntry> profile_entries_;
    int selected_profile_idx_ = -1;
    std::string app_id_tooltip_;
    std::chrono::steady_clock::time_point last_profile_poll_{};

    std::array<char, PATH_BUF_SIZE> input_path_buf_{};
    std::array<char, ID_BUF_SIZE> user_id_in_buf_{};
    std::array<char, ID_BUF_SIZE> user_id_out_buf_{};

    std::stop_source stop_source_;
    std::jthread worker_;
};

} // namespace

int main() {
    try {
        OrangeJuiceApp app;
        app.run();
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Fatal error: %s\n", ex.what());
        return 1;
    }
}
