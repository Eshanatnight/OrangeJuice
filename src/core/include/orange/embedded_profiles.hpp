#pragma once

#include <optional>
#include <span>
#include <string_view>

namespace orange {

struct EmbeddedProfile {
    std::string_view name; // Profile stem, e.g. "Dead Rising Deluxe Remaster v1"
    std::string_view data; // Base64-encoded encrypted GameProfile payload
};

[[nodiscard]] std::span<const EmbeddedProfile> embedded_profiles() noexcept;
[[nodiscard]] std::optional<EmbeddedProfile> find_embedded_profile(std::string_view name) noexcept;

} // namespace orange
