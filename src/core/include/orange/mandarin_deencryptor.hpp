#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace orange {

class MandarinDeencryptor {
public:
    explicit MandarinDeencryptor(std::uint64_t seed = 0) noexcept : mandarin_seed_(seed) {}

    [[nodiscard]] std::uint64_t mandarin_seed() const noexcept { return mandarin_seed_; }
    void set_mandarin_seed(std::uint64_t seed) noexcept { mandarin_seed_ = seed; }

    // Decrypts encrypted_data into decrypted_data (caller sizes decrypted_data to expected length).
    // Note: mutates encrypted_data in place during decryption, matching the original implementation.
    // Throws std::runtime_error on truncated input or checksum mismatch.
    void decrypt_data(
        std::span<std::uint8_t> decrypted_data, std::span<std::uint8_t> encrypted_data, std::uint64_t user_id) const;

    [[nodiscard]] std::vector<std::uint8_t> encrypt_data(
        std::span<const std::uint8_t> decrypted_data, std::uint64_t user_id) const;

    [[nodiscard]] static std::uint64_t calculate_slice_data_checksum(std::span<const std::uint8_t> slice_data);

    [[nodiscard]] static std::uint32_t murmur3_32(std::span<const std::uint32_t> data, std::uint32_t seed = 0) noexcept;

    [[nodiscard]] static std::uint64_t calculate_target_mask(std::span<const std::uint8_t> encrypted_data);
    [[nodiscard]] std::uint64_t calculate_state_for_user_id(std::uint32_t decrypted_data_length) const;
    [[nodiscard]] static bool try_parsed_user_id(std::uint64_t parsed_user_id, std::uint64_t target_mask) noexcept;

private:
    std::uint64_t mandarin_seed_ = 0;
};

} // namespace orange
