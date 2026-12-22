#include "app_window.hpp"

#include "orange/directories.hpp"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>

#include <GLFW/glfw3.h>

#include <stdexcept>

namespace orange::gui {
namespace {

void glfw_error_callback(int /*error*/, const char* /*description*/) {}

} // namespace

AppWindow::AppWindow(const AppWindowConfig& config) : resizable_(config.resizable) {
    glfwSetErrorCallback(glfw_error_callback);
    if (glfwInit() != GLFW_TRUE) {
        throw std::runtime_error("Failed to initialize GLFW.");
    }

#if defined(__APPLE__)
    const char* glsl_version = "#version 150";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#else
    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#endif
    glfwWindowHint(GLFW_RESIZABLE, config.resizable ? GLFW_TRUE : GLFW_FALSE);

    window_ = glfwCreateWindow(config.width, config.height, config.title.c_str(), nullptr, nullptr);
    if (window_ == nullptr) {
        glfwTerminate();
        throw std::runtime_error("Failed to create GLFW window.");
    }

    glfwSetWindowSizeLimits(window_, config.min_width, config.min_height, GLFW_DONT_CARE, GLFW_DONT_CARE);
    glfwMakeContextCurrent(window_);
    glfwSwapInterval(1);

    glfwSetWindowUserPointer(window_, this);
    glfwSetDropCallback(window_, &AppWindow::glfw_drop_handler);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    io.Fonts->AddFontDefault();
    if (!config.icon_font_path.empty() && std::filesystem::exists(config.icon_font_path)) {
        ImFontConfig font_cfg;
        font_cfg.MergeMode = true;
        font_cfg.PixelSnapH = true;
        font_cfg.GlyphMinAdvanceX = 14.0f;
        static constexpr ImWchar ICON_RANGES[] = {0xE000, 0xE018, 0};
        const std::string font_path = config.icon_font_path.string();
        io.Fonts->AddFontFromFileTTF(font_path.c_str(), 15.0f, &font_cfg, ICON_RANGES);
    }

    apply_theme();

    if (!ImGui_ImplGlfw_InitForOpenGL(window_, true)) {
        ImGui::DestroyContext();
        glfwDestroyWindow(window_);
        glfwTerminate();
        throw std::runtime_error("Failed to initialize ImGui GLFW backend.");
    }
    if (!ImGui_ImplOpenGL3_Init(glsl_version)) {
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
        glfwDestroyWindow(window_);
        glfwTerminate();
        throw std::runtime_error("Failed to initialize ImGui OpenGL3 backend.");
    }
}

AppWindow::~AppWindow() {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    if (window_ != nullptr) {
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }
    glfwTerminate();
}

bool AppWindow::should_close() const {
    return glfwWindowShouldClose(window_) != 0;
}

void AppWindow::begin_frame() {
    glfwPollEvents();
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
}

void AppWindow::end_frame() {
    ImGui::Render();
    int display_w = 0;
    int display_h = 0;
    glfwGetFramebufferSize(window_, &display_w, &display_h);
    glViewport(0, 0, display_w, display_h);
    glClearColor(0.09f, 0.09f, 0.11f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    glfwSwapBuffers(window_);
}

void AppWindow::set_resizable(bool resizable) {
    resizable_ = resizable;
    glfwSetWindowAttrib(window_, GLFW_RESIZABLE, resizable ? GLFW_TRUE : GLFW_FALSE);
}

std::filesystem::path AppWindow::resolve_asset(std::string_view file_name, const std::filesystem::path& fallback_path) {
    const std::filesystem::path bundled = directories::root_path() / "assets" / file_name;
    std::error_code ec;
    if (std::filesystem::exists(bundled, ec)) {
        return bundled;
    }
    return fallback_path;
}

void AppWindow::glfw_drop_handler(GLFWwindow* window, int path_count, const char* paths[]) {
    auto* self = static_cast<AppWindow*>(glfwGetWindowUserPointer(window));
    if (self == nullptr || !self->drop_callback_ || path_count <= 0 || paths == nullptr) {
        return;
    }
    std::vector<std::filesystem::path> dropped;
    dropped.reserve(static_cast<std::size_t>(path_count));
    for (int i = 0; i < path_count; ++i) {
        if (paths[i] != nullptr) {
            dropped.emplace_back(paths[i]);
        }
    }
    self->drop_callback_(dropped);
}

void AppWindow::apply_theme() {
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.FrameRounding = 5.0f;
    style.PopupRounding = 5.0f;
    style.GrabRounding = 4.0f;
    style.WindowPadding = ImVec2(14.0f, 12.0f);
    style.FramePadding = ImVec2(8.0f, 6.0f);
    style.ItemSpacing = ImVec2(8.0f, 8.0f);

    auto* colors = style.Colors;
    colors[ImGuiCol_WindowBg] = ImVec4(0.11f, 0.11f, 0.13f, 1.00f);
    colors[ImGuiCol_FrameBg] = ImVec4(0.17f, 0.17f, 0.20f, 1.00f);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.24f, 0.24f, 0.28f, 1.00f);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.28f, 0.25f, 0.21f, 1.00f);
    colors[ImGuiCol_Button] = ImVec4(0.22f, 0.22f, 0.26f, 1.00f);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.86f, 0.45f, 0.12f, 0.85f);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.95f, 0.52f, 0.14f, 1.00f);
    colors[ImGuiCol_Header] = ImVec4(0.86f, 0.45f, 0.12f, 0.45f);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.86f, 0.45f, 0.12f, 0.70f);
    colors[ImGuiCol_HeaderActive] = ImVec4(0.95f, 0.52f, 0.14f, 0.90f);
    colors[ImGuiCol_PlotHistogram] = ImVec4(0.95f, 0.52f, 0.14f, 1.00f);
    colors[ImGuiCol_Border] = ImVec4(0.26f, 0.26f, 0.30f, 1.00f);
}

} // namespace orange::gui
