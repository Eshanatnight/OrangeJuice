#pragma once

#include <string_view>

namespace orange::keychain {

// Format compatibility keys required to read/write existing GameProfile (.bin)
// and encrypted appsettings.bin files created by OrangeJuice.
inline constexpr std::string_view GP_MAGIC = "vZepCnA+/ZmBNcJIr8eGkiT/unH3UArgXCN9KIw/PF4=";
inline constexpr std::string_view SETTINGS_MAGIC = "o7/ZsQIY6KPBCT7wxXY0NRvd55cX1yRalQIKzWgWsko=";

} // namespace orange::keychain
