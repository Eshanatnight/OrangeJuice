#include "orange/gaming_platform.hpp"

#include "endian_io.hpp"
#include "orange/mandarin_deencryptor.hpp"
#include "orange/steam_epic_id.hpp"
#include "orange/urls.hpp"

#include <array>
#include <charconv>
#include <format>
#include <stdexcept>

namespace orange {
namespace {

class DefaultPlatform : public IGamingPlatform {
public:
    std::string_view app_id() const noexcept override { return app_id_; }
    void set_app_id(std::string app_id) override { app_id_ = std::move(app_id); }

    std::string_view user_id_input() const noexcept override { return user_id_input_; }
    void set_user_id_input(std::string user_id) override { user_id_input_ = std::move(user_id); }

    std::string_view user_id_output() const noexcept override { return user_id_output_; }
    void set_user_id_output(std::string user_id) override { user_id_output_ = std::move(user_id); }

    std::uint32_t parse_variant() const noexcept override { return parse_variant_; }
    void set_parse_variant(std::uint32_t variant) noexcept override { parse_variant_ = variant; }

    std::uint64_t get_parsed_user_id_input() const override { return parse_user_id(user_id_input_); }
    std::uint64_t get_parsed_user_id_output() const override { return parse_user_id(user_id_output_); }

    std::uint64_t parse_user_id(std::uint32_t user_id) const override { return user_id; }
    std::uint64_t parse_user_id(std::uint64_t user_id) const override { return user_id; }
    std::uint64_t parse_user_id(std::string_view user_id) const override {
        std::uint64_t value = 0;
        const auto* begin = user_id.data();
        const auto* end = user_id.data() + user_id.size();
        auto [ptr, ec] = std::from_chars(begin, end, value, 10);
        if (user_id.empty() || ec != std::errc{} || ptr != end) {
            throw std::invalid_argument("The provided User ID is not a valid unsigned 64-bit integer.");
        }
        return value;
    }

protected:
    std::string app_id_;
    std::string user_id_input_;
    std::string user_id_output_;
    std::uint32_t parse_variant_ = 0;
};

class OtherPlatform final : public DefaultPlatform {
public:
    void open_store_product_page() const override {}
};

class SteamPlatform final : public DefaultPlatform {
public:
    static constexpr std::string_view STORE_BASE_URL = "https://store.steampowered.com/app";

    void open_store_product_page() const override { urls::open_url(std::format("{}/{}", STORE_BASE_URL, app_id_)); }

    std::uint64_t parse_user_id(std::string_view user_id) const override {
        SteamId steam_id;
        if (!steam_id.set(user_id)) {
            throw std::invalid_argument("The provided User ID is not a valid Steam ID.");
        }
        return apply_variant(steam_id.account_id(), steam_id.steam_id64(), parse_variant_);
    }

    std::uint64_t parse_user_id(std::uint32_t id) const override {
        return apply_variant(id, 0x0110000100000000ull | static_cast<std::uint64_t>(id), parse_variant_);
    }

    std::uint64_t parse_user_id(std::uint64_t id) const override {
        return apply_variant(static_cast<std::uint32_t>(id), id, parse_variant_);
    }

private:
    static constexpr std::uint64_t obfuscate_steam_id(std::uint64_t steam_id) noexcept {
        const std::uint64_t sid = steam_id ^ 0x1A3B5C7DD0C2B4A8ull;
        return ((sid >> 32u) & 0xFFull) | (((sid >> 40u) & 0xFFull) << 8u) | (((sid >> 48u) & 0xFFull) << 16u) |
            (((sid >> 56u) & 0xFFull) << 24u) | ((sid & 0xFFull) << 32u) | (((sid >> 8u) & 0xFFull) << 40u) |
            (((sid >> 16u) & 0xFFull) << 48u) | (((sid >> 24u) & 0xFFull) << 56u);
    }

    static std::uint64_t apply_variant(std::uint32_t uint_id, std::uint64_t ulong_id, std::uint32_t variant) {
        switch (variant) {
        case 0:
            return ulong_id;
        case 1:
            return ~static_cast<std::uint64_t>(uint_id);
        case 2:
            return ~ulong_id;
        case 3:
            return ~obfuscate_steam_id(ulong_id);
        default:
            throw std::runtime_error(std::format("The Steam ID variant '{}' is not supported.", variant));
        }
    }
};

class EpicPlatform final : public DefaultPlatform {
public:
    static constexpr std::string_view STORE_BASE_URL = "https://store.epicgames.com/en/p";

    void open_store_product_page() const override { urls::open_url(std::format("{}/{}", STORE_BASE_URL, app_id_)); }

    std::uint64_t parse_user_id(std::string_view user_id) const override {
        EpicId epic_id;
        if (!epic_id.try_set(user_id)) {
            throw std::invalid_argument("The provided User ID is not a valid Epic ID.");
        }
        const auto [uint_hash, ulong_hash] = compute_hashes(epic_id);
        return apply_variant(uint_hash, ulong_hash, parse_variant_);
    }

    std::uint64_t parse_user_id(std::uint32_t id) const override { return apply_variant(id, id, parse_variant_); }

    std::uint64_t parse_user_id(std::uint64_t id) const override {
        return apply_variant(static_cast<std::uint32_t>(id), id, parse_variant_);
    }

private:
    static std::uint64_t apply_variant(std::uint32_t uint_hash, std::uint64_t ulong_hash, std::uint32_t variant) {
        switch (variant) {
        case 0:
            return ulong_hash;
        case 1:
            return ~static_cast<std::uint64_t>(uint_hash);
        case 2:
            return ~ulong_hash;
        default:
            throw std::runtime_error(std::format("The Epic ID variant '{}' is not supported.", variant));
        }
    }

    static std::pair<std::uint32_t, std::uint64_t> compute_hashes(const EpicId& epic_id) noexcept {
        constexpr std::uint32_t SEED = 0xFFFFFFFFu;
        const auto wide = epic_id.wide_string_le();
        std::array<std::uint32_t, 16> words{};
        for (std::size_t i = 0; i < words.size(); ++i) {
            words[i] = detail::read_le32(wide, i * sizeof(std::uint32_t));
        }
        const auto span = std::span<const std::uint32_t>(words);
        const std::uint32_t hi = MandarinDeencryptor::murmur3_32(span.first(8), SEED);
        const std::uint32_t lo = MandarinDeencryptor::murmur3_32(span.subspan(8, 8), SEED);
        const std::uint64_t ulong_hash = (static_cast<std::uint64_t>(hi) << 32u) | lo;
        const std::uint32_t full_hash = MandarinDeencryptor::murmur3_32(span, SEED);
        return {full_hash, ulong_hash};
    }
};

} // namespace

std::unique_ptr<IGamingPlatform> make_gaming_platform(GamingPlatformEnum platform) {
    switch (platform) {
    case GamingPlatformEnum::Other:
        return std::make_unique<OtherPlatform>();
    case GamingPlatformEnum::Steam:
        return std::make_unique<SteamPlatform>();
    case GamingPlatformEnum::Epic:
        return std::make_unique<EpicPlatform>();
    }
    throw std::runtime_error(
        std::format("The gaming platform '{}' is not supported.", static_cast<std::int32_t>(platform)));
}

} // namespace orange
