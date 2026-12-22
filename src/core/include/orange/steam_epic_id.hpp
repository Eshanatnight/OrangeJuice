#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace orange {

class SteamId {
public:
    enum class AccountType : std::uint8_t {
        Invalid = 0,
        Individual = 1,
        Multiseat = 2,
        GameServer = 3,
        AnonGameServer = 4,
        Pending = 5,
        ContentServer = 6,
        Clan = 7,
        Chat = 8,
        P2PSuperSeeder = 9,
        AnonUser = 10
    };

    enum class Instance : std::uint32_t { Group = 0, Individual = 1 };

    enum class Universe : std::uint8_t {
        IndividualUnspecified = 0,
        Public = 1,
        Beta = 2,
        Internal = 3,
        Dev = 4,
        ReleaseCandidate = 5
    };

    SteamId() = default;
    explicit SteamId(std::uint64_t steam_id64);

    [[nodiscard]] bool set(std::uint64_t steam_id64) noexcept;
    [[nodiscard]] bool set(std::uint32_t account_id,
        Universe universe = Universe::Public,
        AccountType account_type = AccountType::Individual,
        Instance instance = Instance::Individual) noexcept;
    [[nodiscard]] bool set(std::string_view steam_id_text);

    [[nodiscard]] std::uint32_t account_id() const noexcept { return account_id_; }
    [[nodiscard]] AccountType account_type() const noexcept { return static_cast<AccountType>(account_type_); }
    [[nodiscard]] Instance instance() const noexcept { return static_cast<Instance>(instance_); }
    [[nodiscard]] Universe universe() const noexcept { return static_cast<Universe>(universe_); }

    [[nodiscard]] std::uint64_t steam_id64() const noexcept;
    [[nodiscard]] std::string steam2_id() const;
    [[nodiscard]] std::string steam3_id() const;
    [[nodiscard]] std::string steam3_hex() const;

    bool operator==(const SteamId&) const = default;

private:
    [[nodiscard]] bool try_set_steam2(std::string_view text);
    [[nodiscard]] bool try_set_steam3_hex(std::string_view text);
    [[nodiscard]] bool try_set_steam3(std::string_view text);

    std::uint32_t account_id_ = 0;
    std::uint32_t instance_ = static_cast<std::uint32_t>(Instance::Individual);
    std::uint8_t account_type_ = static_cast<std::uint8_t>(AccountType::Individual);
    std::uint8_t universe_ = static_cast<std::uint8_t>(Universe::Public);
};

class EpicId {
public:
    static constexpr std::size_t LENGTH = 32;

    EpicId() = default;

    [[nodiscard]] bool try_set(std::string_view epic_id);
    [[nodiscard]] std::string_view account_id() const noexcept { return account_id_; }
    [[nodiscard]] std::array<std::uint8_t, LENGTH * 2> wide_string_le() const noexcept;

    bool operator==(const EpicId&) const = default;

private:
    std::string account_id_ = "00000000000000000000000000000000";
};

} // namespace orange
