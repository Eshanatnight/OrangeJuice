#pragma once

#include "orange/mandarin_deencryptor.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <queue>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace orange {

enum class MandarinFileFlavor : std::uint32_t { Default = 0x10, Compressible = 0x18 };

class MandarinSlicesQueue {
public:
    explicit MandarinSlicesQueue(std::uint8_t shift) noexcept : shift_(shift) {}

    [[nodiscard]] std::uint8_t shift() const noexcept { return shift_; }
    [[nodiscard]] std::size_t size() const noexcept { return queue_.size(); }
    [[nodiscard]] bool empty() const noexcept { return queue_.empty(); }
    [[nodiscard]] std::size_t total_length() const noexcept { return total_length_; }
    [[nodiscard]] std::size_t total_length_shifted() const noexcept { return total_length_ << shift_; }

    void enqueue(std::uint8_t item);
    [[nodiscard]] std::uint32_t dequeue();
    [[nodiscard]] std::uint32_t dequeue_shifted();

private:
    std::queue<std::uint8_t> queue_;
    std::size_t total_length_ = 0;
    std::uint8_t shift_ = 0;
};

class MandarinHeader {
public:
    static constexpr std::size_t SIZE = 0x10;
    static constexpr std::uint32_t MAGIC = 0x53535344u;

    explicit MandarinHeader(MandarinFileFlavor expected_flavor) noexcept;

    [[nodiscard]] std::uint32_t magic_number() const noexcept { return data_[0]; }
    [[nodiscard]] std::uint32_t encryption_type() const noexcept { return data_[2]; }
    [[nodiscard]] MandarinFileFlavor expected_flavor() const noexcept { return expected_flavor_; }

    void set_data(std::span<const std::uint8_t> raw);
    [[nodiscard]] std::array<std::uint8_t, SIZE> to_bytes() const noexcept;
    void check_integrity() const;

private:
    std::array<std::uint32_t, SIZE / sizeof(std::uint32_t)> data_;
    MandarinFileFlavor expected_flavor_;
};

class MandarinFooter {
public:
    static constexpr std::size_t SIZE = 0x8C;
    static constexpr std::size_t SALT_SIZE = 0x80;

    MandarinFooter() = default;

    [[nodiscard]] std::int64_t decrypted_data_length() const noexcept;
    void set_decrypted_data_length(std::int64_t length) noexcept;

    [[nodiscard]] std::uint32_t signature() const noexcept { return data_.back(); }
    void set_signature(std::uint32_t sig) noexcept { data_.back() = sig; }

    void set_data(std::span<const std::uint8_t> raw);
    [[nodiscard]] std::array<std::uint8_t, SIZE> to_bytes() const noexcept;
    void generate_salt();

private:
    std::array<std::uint32_t, SIZE / sizeof(std::uint32_t)> data_{};
};

class MandarinFile {
public:
    static constexpr std::string_view FILE_EXTENSION = ".bin";

    MandarinFile(const MandarinDeencryptor& deencryptor, MandarinFileFlavor flavor) noexcept;

    [[nodiscard]] bool is_encrypted() const noexcept { return is_encrypted_; }
    [[nodiscard]] const MandarinHeader& header() const noexcept { return header_; }
    [[nodiscard]] const MandarinFooter& footer() const noexcept { return footer_; }
    [[nodiscard]] const std::vector<std::uint8_t>& data() const noexcept { return data_; }
    [[nodiscard]] std::vector<std::uint8_t>& mutable_data() noexcept { return data_; }

    void set_file_data(std::span<const std::uint8_t> raw, bool encrypted_files_only = false);
    [[nodiscard]] std::vector<std::uint8_t> get_file_data();

    void decrypt_file(std::uint64_t user_id);
    void encrypt_file(std::uint64_t user_id);

    // Returns {state, target_mask} for brute-forcing the user ID.
    [[nodiscard]] std::pair<std::uint64_t, std::uint64_t> state_and_target_mask() const;

    [[nodiscard]] static std::vector<std::uint8_t> decompress_data(std::span<const std::uint8_t> compressed_data);
    [[nodiscard]] static std::vector<std::uint8_t> compress_data(std::span<const std::uint8_t> decompressed_data);

private:
    void try_set_file_data(std::span<const std::uint8_t> raw);
    [[nodiscard]] bool is_compression_allowed() const noexcept;

    const MandarinDeencryptor* deencryptor_;
    MandarinFileFlavor flavor_;
    MandarinHeader header_;
    std::vector<std::uint8_t> data_;
    MandarinFooter footer_;
    bool is_encrypted_ = false;
};

} // namespace orange
