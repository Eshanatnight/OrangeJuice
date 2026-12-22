#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace orange {

inline constexpr std::size_t AES_BLOCK_SIZE = 16;
inline constexpr std::size_t AES256_KEY_SIZE = 32;
inline constexpr std::size_t MD5_DIGEST_SIZE = 16;

// Fills out with cryptographically secure random bytes (thread-local CTR_DRBG).
// Throws std::runtime_error on RNG failure.
void random_bytes(std::span<std::uint8_t> out);

[[nodiscard]] std::array<std::uint8_t, MD5_DIGEST_SIZE> md5_digest(std::span<const std::uint8_t> data);

// RAII wrapper holding an expanded AES-128 encryption key schedule.
class Aes128BlockEncryptor {
public:
    explicit Aes128BlockEncryptor(std::span<const std::uint8_t, AES_BLOCK_SIZE> key);
    ~Aes128BlockEncryptor();

    Aes128BlockEncryptor(const Aes128BlockEncryptor&) = delete;
    Aes128BlockEncryptor& operator=(const Aes128BlockEncryptor&) = delete;
    Aes128BlockEncryptor(Aes128BlockEncryptor&&) noexcept;
    Aes128BlockEncryptor& operator=(Aes128BlockEncryptor&&) noexcept;

    void encrypt_block(
        std::span<const std::uint8_t, AES_BLOCK_SIZE> input, std::span<std::uint8_t, AES_BLOCK_SIZE> output) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Mi5hmasH.AesCrypto compatible container format:
//   IV[16] | AES-256-CBC(flag[1] | payload_or_brotli | PKCS7) | salt[64] | MD5[16]
// Throws std::runtime_error on invalid key, corrupted signature, bad padding, or compression error.
[[nodiscard]] std::vector<std::uint8_t> encrypt_container(
    std::span<const std::uint8_t> plaintext, std::span<const std::uint8_t, AES256_KEY_SIZE> key);

[[nodiscard]] std::vector<std::uint8_t> decrypt_container(
    std::span<const std::uint8_t> container, std::span<const std::uint8_t, AES256_KEY_SIZE> key);

[[nodiscard]] std::string encrypt_string_base64(
    std::string_view plaintext, std::span<const std::uint8_t, AES256_KEY_SIZE> key);

[[nodiscard]] std::string decrypt_string_base64(
    std::string_view base64_container, std::span<const std::uint8_t, AES256_KEY_SIZE> key);

[[nodiscard]] std::array<std::uint8_t, AES256_KEY_SIZE> decode_aes256_key_base64(std::string_view base64_key);

} // namespace orange
