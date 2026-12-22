#include "orange/steam_epic_id.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <format>
#include <limits>
#include <vector>

namespace orange {
namespace {

bool starts_with_icase(std::string_view text, std::string_view prefix) noexcept {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const auto a = static_cast<unsigned char>(text[i]);
        const auto b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

bool parse_uint64_decimal(std::string_view text, std::uint64_t& out) noexcept {
    if (text.empty()) {
        return false;
    }
    const auto* begin = text.data();
    const auto* end = text.data() + text.size();
    auto [ptr, ec] = std::from_chars(begin, end, out, 10);
    return ec == std::errc{} && ptr == end;
}

bool parse_uint32_decimal(std::string_view text, std::uint32_t& out) noexcept {
    std::uint64_t wide = 0;
    if (!parse_uint64_decimal(text, wide) || wide > std::numeric_limits<std::uint32_t>::max()) {
        return false;
    }
    out = static_cast<std::uint32_t>(wide);
    return true;
}

std::vector<std::string_view> split_any(std::string_view text, std::string_view delims) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t pos = text.find_first_of(delims, start);
        if (pos == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

std::uint8_t account_type_from_char(char ch) noexcept {
    switch (ch) {
    case 'I':
        return 0;
    case 'U':
        return 1;
    case 'M':
        return 2;
    case 'G':
        return 3;
    case 'A':
        return 4;
    case 'P':
        return 5;
    case 'C':
        return 6;
    case 'g':
        return 7;
    case 'T':
        return 8;
    case 'a':
        return 10;
    default:
        return 9;
    }
}

char char_from_account_type(std::uint8_t type) noexcept {
    switch (type) {
    case 0:
        return 'I';
    case 1:
        return 'U';
    case 2:
        return 'M';
    case 3:
        return 'G';
    case 4:
        return 'A';
    case 5:
        return 'P';
    case 6:
        return 'C';
    case 7:
        return 'g';
    case 8:
        return 'T';
    case 10:
        return 'a';
    default:
        return '\0';
    }
}

std::string_view trim_ascii(std::string_view text) noexcept {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0) {
        text.remove_suffix(1);
    }
    return text;
}

bool is_hex_digit(char ch) noexcept {
    return std::isxdigit(static_cast<unsigned char>(ch)) != 0;
}

} // namespace

SteamId::SteamId(std::uint64_t steam_id64) {
    (void)set(steam_id64);
}

bool SteamId::set(std::uint64_t steam_id64) noexcept {
    const auto high = static_cast<std::uint32_t>(steam_id64 >> 32u);
    account_id_ = static_cast<std::uint32_t>(steam_id64);
    universe_ = static_cast<std::uint8_t>(high >> 24u);
    account_type_ = static_cast<std::uint8_t>((high >> 20u) & 0xFu);
    instance_ = high & 0xFFFFFu;
    return true;
}

bool SteamId::set(std::uint32_t account_id, Universe universe, AccountType account_type, Instance instance) noexcept {
    account_id_ = account_id;
    universe_ = static_cast<std::uint8_t>(universe);
    account_type_ = static_cast<std::uint8_t>(account_type);
    instance_ = static_cast<std::uint32_t>(instance);
    return true;
}

bool SteamId::set(std::string_view steam_id_text) {
    const std::string_view trimmed = trim_ascii(steam_id_text);
    if (trimmed.empty()) {
        return false;
    }

    std::uint64_t numeric = 0;
    if (parse_uint64_decimal(trimmed, numeric)) {
        if (numeric > std::numeric_limits<std::uint32_t>::max()) {
            return set(numeric);
        }
        return set(static_cast<std::uint32_t>(numeric));
    }

    if (starts_with_icase(trimmed, "STEAM_")) {
        return try_set_steam2(trimmed);
    }
    if (starts_with_icase(trimmed, "steam:")) {
        return try_set_steam3_hex(trimmed);
    }
    if (trimmed.front() == '[' && trimmed.back() == ']') {
        return try_set_steam3(trimmed);
    }
    return false;
}

bool SteamId::try_set_steam2(std::string_view text) {
    const auto parts = split_any(text, "_:");
    if (parts.size() != 4u) {
        return false;
    }
    std::uint32_t universe = 0;
    std::uint32_t last_bit = 0;
    std::uint32_t high31 = 0;
    if (!parse_uint32_decimal(parts[1], universe) || !parse_uint32_decimal(parts[2], last_bit) ||
        !parse_uint32_decimal(parts[3], high31) || last_bit > 1u ||
        universe > std::numeric_limits<std::uint8_t>::max()) {
        return false;
    }
    return set((high31 << 1u) | last_bit, static_cast<Universe>(universe));
}

bool SteamId::try_set_steam3_hex(std::string_view text) {
    const auto parts = split_any(text, ":");
    if (parts.size() != 2u || parts[1].empty() || parts[1].size() > 16u) {
        return false;
    }
    std::uint64_t numeric = 0;
    const auto* begin = parts[1].data();
    const auto* end = parts[1].data() + parts[1].size();
    auto [ptr, ec] = std::from_chars(begin, end, numeric, 16);
    if (ec != std::errc{} || ptr != end) {
        return false;
    }
    return set(numeric);
}

bool SteamId::try_set_steam3(std::string_view text) {
    if (text.size() < 2u) {
        return false;
    }
    const auto inner = text.substr(1, text.size() - 2);
    const auto parts = split_any(inner, ":");
    if (parts.size() != 3u) {
        return false;
    }
    const std::uint8_t type_num = parts[0].empty() ? std::uint8_t{9} : account_type_from_char(parts[0][0]);

    std::uint32_t universe = 0;
    std::uint32_t account_id = 0;
    if (!parse_uint32_decimal(parts[1], universe) || !parse_uint32_decimal(parts[2], account_id) ||
        universe > std::numeric_limits<std::uint8_t>::max()) {
        return false;
    }
    return set(account_id, static_cast<Universe>(universe), static_cast<AccountType>(type_num));
}

std::uint64_t SteamId::steam_id64() const noexcept {
    return static_cast<std::uint64_t>(account_id_) | (static_cast<std::uint64_t>(instance_) << 32u) |
        (static_cast<std::uint64_t>(account_type_) << 52u) | (static_cast<std::uint64_t>(universe_) << 56u);
}

std::string SteamId::steam2_id() const {
    return std::format("STEAM_{}:{}:{}", universe_, account_id_ & 1u, account_id_ >> 1u);
}

std::string SteamId::steam3_id() const {
    const char type_ch = char_from_account_type(account_type_);
    if (type_ch == '\0') {
        return std::format("[:{}:{}]", universe_, account_id_);
    }
    return std::format("[{}:{}:{}]", type_ch, universe_, account_id_);
}

std::string SteamId::steam3_hex() const {
    return std::format("steam:{:015x}", steam_id64());
}

bool EpicId::try_set(std::string_view epic_id) {
    const std::string_view trimmed = trim_ascii(epic_id);
    if (trimmed.size() != LENGTH) {
        return false;
    }
    if (!std::all_of(trimmed.begin(), trimmed.end(), is_hex_digit)) {
        return false;
    }
    account_id_.assign(trimmed);
    return true;
}

std::array<std::uint8_t, EpicId::LENGTH * 2> EpicId::wide_string_le() const noexcept {
    std::array<std::uint8_t, LENGTH * 2> bytes{};
    for (std::size_t i = 0; i < LENGTH; ++i) {
        bytes[i * 2u] = static_cast<std::uint8_t>(account_id_[i]);
        bytes[i * 2u + 1u] = 0u;
    }
    return bytes;
}

} // namespace orange
