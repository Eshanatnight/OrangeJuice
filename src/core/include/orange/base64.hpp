#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace orange {

[[nodiscard]] std::string base64_encode(std::span<const std::uint8_t> data);

// Returns std::nullopt on malformed input or invalid padding.
// Ignores ASCII whitespace to match .NET Convert.FromBase64String.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> base64_decode(std::string_view input);

} // namespace orange
