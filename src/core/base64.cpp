#include "orange/base64.hpp"

#include <array>
#include <cstdint>

namespace orange {
namespace {

constexpr std::string_view ENCODE_TABLE = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

constexpr std::array<std::int8_t, 256> make_decode_table() noexcept {
    std::array<std::int8_t, 256> table{};
    table.fill(-1);
    for (std::size_t i = 0; i < ENCODE_TABLE.size(); ++i) {
        table[static_cast<unsigned char>(ENCODE_TABLE[i])] = static_cast<std::int8_t>(i);
    }
    return table;
}

constexpr auto DECODE_TABLE = make_decode_table();

constexpr bool is_ascii_whitespace(unsigned char ch) noexcept {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

} // namespace

std::string base64_encode(std::span<const std::uint8_t> data) {
    if (data.empty()) {
        return {};
    }

    const std::size_t out_len = ((data.size() + 2u) / 3u) * 4u;
    std::string out;
    out.reserve(out_len);

    std::size_t i = 0;
    while (i + 3u <= data.size()) {
        const std::uint32_t triple = (static_cast<std::uint32_t>(data[i]) << 16u) |
            (static_cast<std::uint32_t>(data[i + 1u]) << 8u) | static_cast<std::uint32_t>(data[i + 2u]);
        out.push_back(ENCODE_TABLE[(triple >> 18u) & 0x3Fu]);
        out.push_back(ENCODE_TABLE[(triple >> 12u) & 0x3Fu]);
        out.push_back(ENCODE_TABLE[(triple >> 6u) & 0x3Fu]);
        out.push_back(ENCODE_TABLE[triple & 0x3Fu]);
        i += 3u;
    }

    const std::size_t rem = data.size() - i;
    if (rem == 1u) {
        const std::uint32_t triple = static_cast<std::uint32_t>(data[i]) << 16u;
        out.push_back(ENCODE_TABLE[(triple >> 18u) & 0x3Fu]);
        out.push_back(ENCODE_TABLE[(triple >> 12u) & 0x3Fu]);
        out.push_back('=');
        out.push_back('=');
    } else if (rem == 2u) {
        const std::uint32_t triple =
            (static_cast<std::uint32_t>(data[i]) << 16u) | (static_cast<std::uint32_t>(data[i + 1u]) << 8u);
        out.push_back(ENCODE_TABLE[(triple >> 18u) & 0x3Fu]);
        out.push_back(ENCODE_TABLE[(triple >> 12u) & 0x3Fu]);
        out.push_back(ENCODE_TABLE[(triple >> 6u) & 0x3Fu]);
        out.push_back('=');
    }

    return out;
}

std::optional<std::vector<std::uint8_t>> base64_decode(std::string_view input) {
    std::vector<std::uint8_t> out;
    out.reserve((input.size() / 4u) * 3u);

    std::array<std::uint8_t, 4> quartet{};
    std::size_t q_len = 0;
    std::size_t padding = 0;
    bool seen_padding = false;

    for (const char raw_ch : input) {
        const auto ch = static_cast<unsigned char>(raw_ch);
        if (is_ascii_whitespace(ch)) {
            continue;
        }
        if (ch == '=') {
            if (q_len < 2u || padding >= 2u) {
                return std::nullopt;
            }
            seen_padding = true;
            ++padding;
            quartet[q_len++] = 0;
        } else {
            if (seen_padding) {
                return std::nullopt;
            }
            const auto val = DECODE_TABLE[ch];
            if (val < 0) {
                return std::nullopt;
            }
            quartet[q_len++] = static_cast<std::uint8_t>(val);
        }

        if (q_len == 4u) {
            const std::uint32_t triple = (static_cast<std::uint32_t>(quartet[0]) << 18u) |
                (static_cast<std::uint32_t>(quartet[1]) << 12u) | (static_cast<std::uint32_t>(quartet[2]) << 6u) |
                static_cast<std::uint32_t>(quartet[3]);

            out.push_back(static_cast<std::uint8_t>((triple >> 16u) & 0xFFu));
            if (padding < 2u) {
                out.push_back(static_cast<std::uint8_t>((triple >> 8u) & 0xFFu));
            }
            if (padding == 0u) {
                out.push_back(static_cast<std::uint8_t>(triple & 0xFFu));
            }
            q_len = 0u;
        }
    }

    if (q_len != 0u) {
        return std::nullopt;
    }

    return out;
}

} // namespace orange
