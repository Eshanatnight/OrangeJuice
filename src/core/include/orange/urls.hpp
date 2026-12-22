#pragma once

#include <string_view>

namespace orange::urls {

inline constexpr std::string_view AUTHORS_GITHUB = "https://github.com/Eshanatnight";
inline constexpr std::string_view PROJECTS_REPO = "https://github.com/Eshanatnight/OrangeJuice";

// Validates that url uses http:// or https:// and opens it with the OS handler.
// Throws std::invalid_argument on unsupported scheme and std::runtime_error on launch failure.
void open_url(std::string_view url);

inline void open_authors_github() {
    open_url(AUTHORS_GITHUB);
}
inline void open_projects_repo() {
    open_url(PROJECTS_REPO);
}

} // namespace orange::urls
