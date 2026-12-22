#pragma once

#include <bit>
#include <cstdint>
#include <cstring>
#include <span>

namespace orange::detail {

[[nodiscard]] constexpr std::uint64_t byte_swap64(std::uint64_t value) noexcept {
    return ((value & 0x00000000000000FFull) << 56) | ((value & 0x000000000000FF00ull) << 40) |
        ((value & 0x0000000000FF0000ull) << 24) | ((value & 0x00000000FF000000ull) << 8) |
        ((value & 0x000000FF00000000ull) >> 8) | ((value & 0x0000FF0000000000ull) >> 24) |
        ((value & 0x00FF000000000000ull) >> 40) | ((value & 0xFF00000000000000ull) >> 56);
}

[[nodiscard]] constexpr std::uint32_t byte_swap32(std::uint32_t value) noexcept {
    return ((value & 0x000000FFu) << 24) | ((value & 0x0000FF00u) << 8) | ((value & 0x00FF0000u) >> 8) |
        ((value & 0xFF000000u) >> 24);
}

[[nodiscard]] inline std::uint32_t read_le32(std::span<const std::uint8_t> bytes, std::size_t offset = 0) noexcept {
    std::uint32_t value = 0;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    if constexpr (std::endian::native == std::endian::big) {
        return byte_swap32(value);
    }
    return value;
}

[[nodiscard]] inline std::uint64_t read_le64(std::span<const std::uint8_t> bytes, std::size_t offset = 0) noexcept {
    std::uint64_t value = 0;
    std::memcpy(&value, bytes.data() + offset, sizeof(value));
    if constexpr (std::endian::native == std::endian::big) {
        return byte_swap64(value);
    }
    return value;
}

inline void write_le32(std::span<std::uint8_t> bytes, std::size_t offset, std::uint32_t value) noexcept {
    if constexpr (std::endian::native == std::endian::big) {
        value = byte_swap32(value);
    }
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

inline void write_le64(std::span<std::uint8_t> bytes, std::size_t offset, std::uint64_t value) noexcept {
    if constexpr (std::endian::native == std::endian::big) {
        value = byte_swap64(value);
    }
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

} // namespace orange::detail
