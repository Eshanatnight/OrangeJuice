#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

struct GLFWwindow;

namespace orange::gui {

struct AppWindowConfig {
    std::string title;
    int width = 700;
    int height = 340;
    int min_width = 700;
    int min_height = 340;
    bool resizable = true;
    std::filesystem::path icon_font_path;
};

class AppWindow {
public:
    using DropCallback = std::function<void(const std::vector<std::filesystem::path>&)>;

    explicit AppWindow(const AppWindowConfig& config);
    ~AppWindow();

    AppWindow(const AppWindow&) = delete;
    AppWindow& operator=(const AppWindow&) = delete;
    AppWindow(AppWindow&&) = delete;
    AppWindow& operator=(AppWindow&&) = delete;

    [[nodiscard]] bool should_close() const;
    void begin_frame();
    void end_frame();

    void set_resizable(bool resizable);
    [[nodiscard]] bool resizable() const noexcept { return resizable_; }

    void set_drop_callback(DropCallback callback) { drop_callback_ = std::move(callback); }
    [[nodiscard]] GLFWwindow* native_window() const noexcept { return window_; }

    [[nodiscard]] static std::filesystem::path resolve_asset(
        std::string_view file_name, const std::filesystem::path& fallback_path);

private:
    static void glfw_drop_handler(GLFWwindow* window, int path_count, const char* paths[]);
    void apply_theme();

    GLFWwindow* window_ = nullptr;
    bool resizable_ = true;
    DropCallback drop_callback_;
};

} // namespace orange::gui
