#include "orange/crypto.hpp"

#include "orange/base64.hpp"
#include "orange/compression.hpp"

#include <mbedtls/aes.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/md5.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace orange {
namespace {

constexpr std::size_t CONTAINER_SALT_SIZE = 64;
constexpr std::size_t MIN_CONTAINER_SIZE = AES_BLOCK_SIZE + AES_BLOCK_SIZE + CONTAINER_SALT_SIZE + MD5_DIGEST_SIZE;
constexpr std::uint8_t FLAG_UNCOMPRESSED = 0x00;
constexpr std::uint8_t FLAG_BROTLI_COMPRESSED = 0x01;

struct DrbgContext {
    mbedtls_entropy_context entropy{};
    mbedtls_ctr_drbg_context ctr_drbg{};

    DrbgContext() {
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&ctr_drbg);
        constexpr std::string_view PERS = "OrangeJuice";
        const int rc = mbedtls_ctr_drbg_seed(&ctr_drbg, mbedtls_entropy_func, &entropy,
            reinterpret_cast<const unsigned char*>(PERS.data()), PERS.size());
        if (rc != 0) {
            mbedtls_ctr_drbg_free(&ctr_drbg);
            mbedtls_entropy_free(&entropy);
            throw std::runtime_error("Failed to seed CSPRNG.");
        }
    }

    ~DrbgContext() {
        mbedtls_ctr_drbg_free(&ctr_drbg);
        mbedtls_entropy_free(&entropy);
    }

    DrbgContext(const DrbgContext&) = delete;
    DrbgContext& operator=(const DrbgContext&) = delete;
    DrbgContext(DrbgContext&&) = delete;
    DrbgContext& operator=(DrbgContext&&) = delete;
};

struct AesContextGuard {
    mbedtls_aes_context ctx{};

    AesContextGuard() { mbedtls_aes_init(&ctx); }
    ~AesContextGuard() { mbedtls_aes_free(&ctx); }

    AesContextGuard(const AesContextGuard&) = delete;
    AesContextGuard& operator=(const AesContextGuard&) = delete;
    AesContextGuard(AesContextGuard&&) = delete;
    AesContextGuard& operator=(AesContextGuard&&) = delete;
};

bool constant_time_equal(std::span<const std::uint8_t> a, std::span<const std::uint8_t> b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    std::uint8_t diff = 0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        diff |= static_cast<std::uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

} // namespace

struct Aes128BlockEncryptor::Impl {
    mbedtls_aes_context ctx{};

    Impl() { mbedtls_aes_init(&ctx); }
    ~Impl() { mbedtls_aes_free(&ctx); }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;
};

Aes128BlockEncryptor::Aes128BlockEncryptor(std::span<const std::uint8_t, AES_BLOCK_SIZE> key)
    : impl_(std::make_unique<Impl>()) {
    if (mbedtls_aes_setkey_enc(&impl_->ctx, key.data(), 128) != 0) {
        throw std::runtime_error("Failed to initialize AES-128 encryption key.");
    }
}

Aes128BlockEncryptor::~Aes128BlockEncryptor() = default;
Aes128BlockEncryptor::Aes128BlockEncryptor(Aes128BlockEncryptor&&) noexcept = default;
Aes128BlockEncryptor& Aes128BlockEncryptor::operator=(Aes128BlockEncryptor&&) noexcept = default;

void Aes128BlockEncryptor::encrypt_block(
    std::span<const std::uint8_t, AES_BLOCK_SIZE> input, std::span<std::uint8_t, AES_BLOCK_SIZE> output) const {
    if (mbedtls_aes_crypt_ecb(&impl_->ctx, MBEDTLS_AES_ENCRYPT, input.data(), output.data()) != 0) {
        throw std::runtime_error("AES-128 block encryption failed.");
    }
}

void random_bytes(std::span<std::uint8_t> out) {
    if (out.empty()) {
        return;
    }
    thread_local DrbgContext drbg;
    if (mbedtls_ctr_drbg_random(&drbg.ctr_drbg, out.data(), out.size()) != 0) {
        throw std::runtime_error("CSPRNG random byte generation failed.");
    }
}

std::array<std::uint8_t, MD5_DIGEST_SIZE> md5_digest(std::span<const std::uint8_t> data) {
    std::array<std::uint8_t, MD5_DIGEST_SIZE> digest{};
    if (mbedtls_md5(data.data(), data.size(), digest.data()) != 0) {
        throw std::runtime_error("MD5 computation failed.");
    }
    return digest;
}

std::vector<std::uint8_t> encrypt_container(
    std::span<const std::uint8_t> plaintext, std::span<const std::uint8_t, AES256_KEY_SIZE> key) {
    std::array<std::uint8_t, AES_BLOCK_SIZE> iv{};
    random_bytes(iv);

    const std::vector<std::uint8_t> compressed = brotli_compress(plaintext);
    const bool use_compressed = compressed.size() < plaintext.size();
    const std::span<const std::uint8_t> payload =
        use_compressed ? std::span<const std::uint8_t>(compressed) : plaintext;

    const std::size_t raw_len = 1u + payload.size();
    const std::size_t pad_len = AES_BLOCK_SIZE - (raw_len % AES_BLOCK_SIZE);
    const std::size_t padded_len = raw_len + pad_len;

    const std::size_t total_len = AES_BLOCK_SIZE + padded_len + CONTAINER_SALT_SIZE + MD5_DIGEST_SIZE;
    std::vector<std::uint8_t> container(total_len);

    // IV
    std::copy(iv.begin(), iv.end(), container.begin());

    // Flag + payload + PKCS7 padding
    std::vector<std::uint8_t> to_encrypt(padded_len);
    to_encrypt[0] = use_compressed ? FLAG_BROTLI_COMPRESSED : FLAG_UNCOMPRESSED;
    std::copy(payload.begin(), payload.end(), to_encrypt.begin() + 1);
    std::fill(to_encrypt.begin() + static_cast<std::ptrdiff_t>(raw_len), to_encrypt.end(),
        static_cast<std::uint8_t>(pad_len));

    AesContextGuard aes;
    if (mbedtls_aes_setkey_enc(&aes.ctx, key.data(), 256) != 0) {
        throw std::runtime_error("Failed to initialize AES-256 encryption key.");
    }

    std::array<std::uint8_t, AES_BLOCK_SIZE> cbc_iv = iv;
    if (mbedtls_aes_crypt_cbc(&aes.ctx, MBEDTLS_AES_ENCRYPT, padded_len, cbc_iv.data(), to_encrypt.data(),
            container.data() + AES_BLOCK_SIZE) != 0) {
        throw std::runtime_error("AES-256-CBC encryption failed.");
    }

    // Trailing random salt
    const std::size_t salt_offset = AES_BLOCK_SIZE + padded_len;
    random_bytes(std::span<std::uint8_t>(container).subspan(salt_offset, CONTAINER_SALT_SIZE));

    // Trailing MD5 checksum over everything before signature
    const std::size_t sig_offset = salt_offset + CONTAINER_SALT_SIZE;
    const auto sig = md5_digest(std::span<const std::uint8_t>(container).first(sig_offset));
    std::copy(sig.begin(), sig.end(), container.begin() + static_cast<std::ptrdiff_t>(sig_offset));

    return container;
}

std::vector<std::uint8_t> decrypt_container(
    std::span<const std::uint8_t> container, std::span<const std::uint8_t, AES256_KEY_SIZE> key) {
    if (container.size() < MIN_CONTAINER_SIZE) {
        throw std::runtime_error("Encrypted container is too short.");
    }

    const std::size_t signed_len = container.size() - MD5_DIGEST_SIZE;
    const auto expected_sig = md5_digest(container.first(signed_len));
    const auto actual_sig = container.subspan(signed_len, MD5_DIGEST_SIZE);
    if (!constant_time_equal(expected_sig, actual_sig)) {
        throw std::runtime_error("Invalid encrypted container signature.");
    }

    const std::size_t cipher_len = container.size() - AES_BLOCK_SIZE - CONTAINER_SALT_SIZE - MD5_DIGEST_SIZE;
    if (cipher_len == 0u || (cipher_len % AES_BLOCK_SIZE) != 0u) {
        throw std::runtime_error("Encrypted container ciphertext length is invalid.");
    }

    std::array<std::uint8_t, AES_BLOCK_SIZE> cbc_iv{};
    std::copy_n(container.data(), AES_BLOCK_SIZE, cbc_iv.data());

    AesContextGuard aes;
    if (mbedtls_aes_setkey_dec(&aes.ctx, key.data(), 256) != 0) {
        throw std::runtime_error("Failed to initialize AES-256 decryption key.");
    }

    std::vector<std::uint8_t> decrypted(cipher_len);
    if (mbedtls_aes_crypt_cbc(&aes.ctx, MBEDTLS_AES_DECRYPT, cipher_len, cbc_iv.data(),
            container.data() + AES_BLOCK_SIZE, decrypted.data()) != 0) {
        throw std::runtime_error("AES-256-CBC decryption failed.");
    }

    // Validate PKCS7 padding strictly.
    const std::size_t pad_len = decrypted.back();
    if (pad_len == 0u || pad_len > AES_BLOCK_SIZE || pad_len > decrypted.size()) {
        throw std::runtime_error("Invalid PKCS7 padding length.");
    }
    for (std::size_t i = decrypted.size() - pad_len; i < decrypted.size(); ++i) {
        if (decrypted[i] != pad_len) {
            throw std::runtime_error("Invalid PKCS7 padding bytes.");
        }
    }
    decrypted.resize(decrypted.size() - pad_len);

    if (decrypted.empty()) {
        throw std::runtime_error("Decrypted container payload is empty.");
    }

    const std::uint8_t flag = decrypted[0];
    const auto payload = std::span<const std::uint8_t>(decrypted).subspan(1);
    if (flag == FLAG_BROTLI_COMPRESSED) {
        return brotli_decompress(payload);
    }
    if (flag == FLAG_UNCOMPRESSED) {
        return {payload.begin(), payload.end()};
    }
    throw std::runtime_error("Unsupported container compression flag.");
}

std::string encrypt_string_base64(std::string_view plaintext, std::span<const std::uint8_t, AES256_KEY_SIZE> key) {
    const std::span<const std::uint8_t> bytes(
        reinterpret_cast<const std::uint8_t*>(plaintext.data()), plaintext.size());
    return base64_encode(encrypt_container(bytes, key));
}

std::string decrypt_string_base64(
    std::string_view base64_container, std::span<const std::uint8_t, AES256_KEY_SIZE> key) {
    const auto decoded = base64_decode(base64_container);
    if (!decoded.has_value()) {
        throw std::runtime_error("Input is not valid Base64.");
    }
    const auto plain = decrypt_container(*decoded, key);
    return {reinterpret_cast<const char*>(plain.data()), plain.size()};
}

std::array<std::uint8_t, AES256_KEY_SIZE> decode_aes256_key_base64(std::string_view base64_key) {
    const auto decoded = base64_decode(base64_key);
    if (!decoded.has_value() || decoded->size() != AES256_KEY_SIZE) {
        throw std::runtime_error("Encryption key must be a valid Base64-encoded 32-byte key.");
    }
    std::array<std::uint8_t, AES256_KEY_SIZE> key{};
    std::copy(decoded->begin(), decoded->end(), key.begin());
    return key;
}

} // namespace orange
