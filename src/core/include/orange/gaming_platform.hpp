#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace orange {

// Numeric values are persisted in GameProfile files and must not change.
enum class GamingPlatformEnum : std::int32_t { Other = 0, Steam = 1, Epic = 2 };

class IGamingPlatform {
public:
    virtual ~IGamingPlatform() = default;

    IGamingPlatform(const IGamingPlatform&) = delete;
    IGamingPlatform& operator=(const IGamingPlatform&) = delete;
    IGamingPlatform(IGamingPlatform&&) = delete;
    IGamingPlatform& operator=(IGamingPlatform&&) = delete;

    [[nodiscard]] virtual std::string_view app_id() const noexcept = 0;
    virtual void set_app_id(std::string app_id) = 0;

    [[nodiscard]] virtual std::string_view user_id_input() const noexcept = 0;
    virtual void set_user_id_input(std::string user_id) = 0;

    [[nodiscard]] virtual std::string_view user_id_output() const noexcept = 0;
    virtual void set_user_id_output(std::string user_id) = 0;

    [[nodiscard]] virtual std::uint32_t parse_variant() const noexcept = 0;
    virtual void set_parse_variant(std::uint32_t variant) noexcept = 0;

    virtual void open_store_product_page() const = 0;

    [[nodiscard]] virtual std::uint64_t get_parsed_user_id_input() const = 0;
    [[nodiscard]] virtual std::uint64_t get_parsed_user_id_output() const = 0;

    [[nodiscard]] virtual std::uint64_t parse_user_id(std::uint32_t user_id) const = 0;
    [[nodiscard]] virtual std::uint64_t parse_user_id(std::uint64_t user_id) const = 0;
    [[nodiscard]] virtual std::uint64_t parse_user_id(std::string_view user_id) const = 0;

protected:
    IGamingPlatform() = default;
};

struct GamingPlatformOption {
    GamingPlatformEnum platform;
    std::string_view friendly_name;
};

// Sorted alphabetically by friendly name, matching the WPF editor dropdown.
[[nodiscard]] constexpr std::array<GamingPlatformOption, 3> gaming_platform_options() noexcept {
    return {{
        {.platform = GamingPlatformEnum::Epic, .friendly_name = "Epic Games Store"},
        {.platform = GamingPlatformEnum::Other, .friendly_name = "Other"},
        {.platform = GamingPlatformEnum::Steam, .friendly_name = "Steam"},
    }};
}

[[nodiscard]] std::unique_ptr<IGamingPlatform> make_gaming_platform(GamingPlatformEnum platform);

} // namespace orange
