#include "app_window.hpp"
#include "file_dialogs.hpp"
#include "icon_font.hpp"
#include "image_texture.hpp"
#include "orange/base64.hpp"
#include "orange/game_profile.hpp"
#include "orange/gaming_platform.hpp"
#include "orange/keychain.hpp"
#include "orange/mandarin_file.hpp"
#include "orange/urls.hpp"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace orange;
using namespace orange::gui;

constexpr std::string_view APP_TITLE = "GameProfile Editor";
constexpr std::size_t TEXT_BUF_SIZE = 512;

void copy_to_buffer(std::span<char> buf, std::string_view text) noexcept {
    if (buf.empty()) {
        return;
    }
    const std::size_t count = std::min(buf.size() - 1u, text.size());
    std::memcpy(buf.data(), text.data(), count);
    buf[count] = '\0';
}

std::string to_lower_ascii(std::string_view text) {
    std::string out(text);
    std::transform(
        out.begin(), out.end(), out.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return out;
}

class ProfileEditorApp {
public:
    ProfileEditorApp()
        : window_(AppWindowConfig{
              .title = std::string(APP_TITLE),
              .width = 640,
              .height = 490,
              .min_width = 600,
              .min_height = 465,
              .resizable = true,
              .icon_font_path = AppWindow::resolve_asset(
                  "IconFont.otf", std::filesystem::path(ORANGE_PROFILE_EDITOR_ASSETS_DIR) / "IconFont.otf"),
          }) {
        manager_.set_encryptor(keychain::GP_MAGIC);
        manager_.new_profile();
        sync_buffers_from_manager();

        window_.set_drop_callback([this](const std::vector<std::filesystem::path>& paths) {
            if (paths.empty()) {
                return;
            }
            const auto& p = paths.front();
            const std::string ext = to_lower_ascii(p.extension().string());
            if (ext == ".bin") {
                load_profile_file(p);
            } else if (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp") {
                import_icon_file(p);
            }
        });
    }

    void run() {
        while (!window_.should_close() && !request_exit_) {
            window_.begin_frame();
            handle_shortcuts();
            render_ui();
            window_.end_frame();
        }
    }

private:
    void sync_buffers_from_manager() {
        const auto& p = manager_.profile();
        copy_to_buffer(filename_buf_, manager_.current_profile_name());
        copy_to_buffer(title_buf_, p.game_title);
        copy_to_buffer(app_id_buf_, p.app_id);
        copy_to_buffer(seed_buf_, std::to_string(p.mandarin_seed));
        copy_to_buffer(variant_buf_, std::to_string(p.parse_variant));
        refresh_icon_texture();
    }

    void sync_manager_from_buffers() {
        manager_.set_current_profile_name(filename_buf_.data());
        auto& p = manager_.mutable_profile();
        p.game_title = title_buf_.data();
        p.app_id = app_id_buf_.data();

        std::uint64_t seed = 0;
        const std::string_view seed_sv(seed_buf_.data());
        const auto [sptr, sec] = std::from_chars(seed_sv.data(), seed_sv.data() + seed_sv.size(), seed, 10);
        if (sec == std::errc{} && sptr == seed_sv.data() + seed_sv.size()) {
            p.mandarin_seed = seed;
        }

        std::uint32_t variant = 0;
        const std::string_view var_sv(variant_buf_.data());
        const auto [vptr, vec] = std::from_chars(var_sv.data(), var_sv.data() + var_sv.size(), variant, 10);
        if (vec == std::errc{} && vptr == var_sv.data() + var_sv.size()) {
            p.parse_variant = variant;
        }
    }

    void refresh_icon_texture() {
        const auto& b64 = manager_.profile().base64_gp_icon;
        if (b64.empty()) {
            icon_tex_.reset();
            return;
        }
        if (const auto bytes = base64_decode(b64); bytes.has_value()) {
            (void)icon_tex_.load_from_memory(*bytes);
        } else {
            icon_tex_.reset();
        }
    }

    void load_profile_file(const std::filesystem::path& path) {
        try {
            manager_.load(path);
            sync_buffers_from_manager();
            status_text_ = "GameProfile loaded.";
        } catch (const std::exception&) {
            status_text_ = "Invalid GameProfile.";
        }
    }

    void import_icon_file(const std::filesystem::path& path) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) {
            status_text_ = "Failed to open image.";
            return;
        }
        const auto sz = in.tellg();
        if (sz <= 0) {
            status_text_ = "Image file is empty.";
            return;
        }
        std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
        in.seekg(0, std::ios::beg);
        in.read(reinterpret_cast<char*>(bytes.data()), sz);
        manager_.mutable_profile().base64_gp_icon = base64_encode(bytes);
        refresh_icon_texture();
        status_text_ = "GameProfile Icon imported.";
    }

    void export_icon_file(const std::filesystem::path& path) {
        const auto bytes = base64_decode(manager_.profile().base64_gp_icon);
        if (!bytes.has_value()) {
            status_text_ = "No valid icon to export.";
            return;
        }
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) {
            status_text_ = "Failed to write icon file.";
            return;
        }
        out.write(reinterpret_cast<const char*>(bytes->data()), static_cast<std::streamsize>(bytes->size()));
        status_text_ = "GameProfile Icon exported.";
    }

    void action_new() {
        manager_.new_profile();
        sync_buffers_from_manager();
        status_text_ = "New GameProfile created.";
    }

    void action_open() {
        constexpr std::array<DialogFilter, 1> FILTERS{{{"Game Profile", "bin"}}};
        if (const auto path = open_file_dialog(FILTERS, manager_.directory()); path.has_value()) {
            load_profile_file(*path);
        }
    }

    void action_save() {
        try {
            sync_manager_from_buffers();
            manager_.save();
            copy_to_buffer(filename_buf_, manager_.current_profile_name());
            status_text_ = "GameProfile saved.";
        } catch (const std::exception& ex) {
            status_text_ = std::format("Save failed: {}", ex.what());
        }
    }

    void action_save_as() {
        constexpr std::array<DialogFilter, 1> FILTERS{{{"Game Profile", "bin"}}};
        const std::string default_name = manager_.current_profile_name().empty()
            ? std::string(GameProfileManager::NEW_PROFILE_NAME)
            : manager_.current_profile_name();
        if (const auto path = save_file_dialog(FILTERS, default_name + ".bin", manager_.directory());
            path.has_value()) {
            try {
                sync_manager_from_buffers();
                manager_.save(*path);
                status_text_ = "GameProfile saved as new file.";
            } catch (const std::exception& ex) {
                status_text_ = std::format("Save failed: {}", ex.what());
            }
        }
    }

    void handle_shortcuts() {
        const ImGuiIO& io = ImGui::GetIO();
        if (!io.KeyCtrl) {
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_N, false)) {
            action_new();
        } else if (ImGui::IsKeyPressed(ImGuiKey_O, false)) {
            action_open();
        } else if (io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            action_save_as();
        } else if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            action_save();
        }
    }

    void render_ui() {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->WorkPos);
        ImGui::SetNextWindowSize(vp->WorkSize);
        constexpr ImGuiWindowFlags ROOT_FLAGS = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar;

        ImGui::Begin("##EditorRoot", nullptr, ROOT_FLAGS);

        if (ImGui::BeginMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("New", "Ctrl+N")) {
                    action_new();
                }
                if (ImGui::MenuItem("Open", "Ctrl+O")) {
                    action_open();
                }
                if (ImGui::MenuItem("Save", "Ctrl+S")) {
                    action_save();
                }
                if (ImGui::MenuItem("Save As...", "Ctrl+Shift+S")) {
                    action_save_as();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Exit")) {
                    request_exit_ = true;
                }
                ImGui::EndMenu();
            }

            const std::string meta = std::format("v{} by {}", ORANGE_APP_VERSION, ORANGE_APP_AUTHOR);
            const float right_w = ImGui::CalcTextSize(meta.c_str()).x + 56.0f;
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - right_w));
            ImGui::TextUnformatted(meta.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                ImGui::SetTooltip("Visit Author's GitHub");
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                try {
                    urls::open_authors_github();
                } catch (const std::exception&) {
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton(icons::GITHUB)) {
                try {
                    urls::open_projects_repo();
                } catch (const std::exception&) {
                }
            }
            ImGui::EndMenuBar();
        }

        const float body_height = std::max(100.0f, ImGui::GetContentRegionAvail().y - 46.0f);
        ImGui::BeginChild("##EditorBody", ImVec2(0.0f, body_height), ImGuiChildFlags_None);

        ImGui::TextUnformatted("Filename");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##Filename", filename_buf_.data(), filename_buf_.size());

        ImGui::Spacing();
        ImGui::TextUnformatted("Game Title");
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::InputText("##GameTitle", title_buf_.data(), title_buf_.size());

        ImGui::Spacing();
        if (ImGui::BeginTable("##PlatformAppId", 2, ImGuiTableFlags_None)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted("Gaming Platform");
            ImGui::SetNextItemWidth(-FLT_MIN);
            const auto options = gaming_platform_options();
            const std::string_view current_name = [&] {
                for (const auto& opt : options) {
                    if (opt.platform == manager_.profile().platform) {
                        return opt.friendly_name;
                    }
                }
                return std::string_view("Other");
            }();
            if (ImGui::BeginCombo("##Platform", current_name.data())) {
                for (const auto& opt : options) {
                    const bool selected = (manager_.profile().platform == opt.platform);
                    if (ImGui::Selectable(opt.friendly_name.data(), selected)) {
                        manager_.mutable_profile().platform = opt.platform;
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }

            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted("App ID");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputText("##AppId", app_id_buf_.data(), app_id_buf_.size());
            ImGui::EndTable();
        }

        ImGui::Spacing();
        if (ImGui::BeginTable("##SeedVariant", 2, ImGuiTableFlags_None)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted("Mandarin Seed");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputText("##Seed", seed_buf_.data(), seed_buf_.size(), ImGuiInputTextFlags_CharsDecimal);

            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted("User ID Parsing Variant");
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputText("##Variant", variant_buf_.data(), variant_buf_.size(), ImGuiInputTextFlags_CharsDecimal);
            ImGui::EndTable();
        }

        ImGui::Spacing();
        if (ImGui::BeginTable("##FlavorIcon", 2, ImGuiTableFlags_None)) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted("Mandarin Flavor");
            ImGui::SetNextItemWidth(-FLT_MIN);
            const char* flavor_label = manager_.profile().mandarin_file_flavor == MandarinFileFlavor::Compressible
                ? "Compressible"
                : "Default";
            if (ImGui::BeginCombo("##Flavor", flavor_label)) {
                constexpr std::array<std::pair<MandarinFileFlavor, const char*>, 2> FLAVORS{{
                    {MandarinFileFlavor::Default, "Default"},
                    {MandarinFileFlavor::Compressible, "Compressible"},
                }};
                for (const auto& [val, label] : FLAVORS) {
                    const bool selected = (manager_.profile().mandarin_file_flavor == val);
                    if (ImGui::Selectable(label, selected)) {
                        manager_.mutable_profile().mandarin_file_flavor = val;
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }

            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted("GameProfile Icon (png; jpg; bmp) [32x32]");
            if (icon_tex_.valid()) {
                ImGui::Image(static_cast<ImTextureID>(icon_tex_.id()), ImVec2(32.0f, 32.0f));
            } else {
                ImGui::Button("32x32", ImVec2(32.0f, 32.0f));
            }
            ImGui::SameLine();
            if (ImGui::Button(std::format("{} Import Image", icons::IMPORT).c_str())) {
                constexpr std::array<DialogFilter, 1> IMG_FILTERS{{{"Image Files", "png,jpg,jpeg,bmp"}}};
                if (const auto path = open_file_dialog(IMG_FILTERS); path.has_value()) {
                    import_icon_file(*path);
                }
            }
            ImGui::SameLine();
            if (ImGui::Button(std::format("{} Export Image", icons::EXPORT).c_str())) {
                constexpr std::array<DialogFilter, 1> IMG_FILTERS{{{"Image Files", "png,jpg,jpeg,bmp"}}};
                if (const auto path = save_file_dialog(IMG_FILTERS, "gpicon.png"); path.has_value()) {
                    export_icon_file(*path);
                }
            }
            ImGui::EndTable();
        }

        ImGui::EndChild();

        ImGui::Separator();
        ImGui::ProgressBar(1.0f, ImVec2(-FLT_MIN, 8.0f), "");
        ImGui::TextUnformatted(status_text_.c_str());

        ImGui::End();
    }

    AppWindow window_;
    GameProfileManager manager_;
    ImageTexture icon_tex_;
    std::string status_text_ = "Ready";
    bool request_exit_ = false;

    std::array<char, TEXT_BUF_SIZE> filename_buf_{};
    std::array<char, TEXT_BUF_SIZE> title_buf_{};
    std::array<char, TEXT_BUF_SIZE> app_id_buf_{};
    std::array<char, 64> seed_buf_{};
    std::array<char, 64> variant_buf_{};
};

} // namespace

int main() {
    try {
        ProfileEditorApp app;
        app.run();
        return 0;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "Fatal error: %s\n", ex.what());
        return 1;
    }
}
