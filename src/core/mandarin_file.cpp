#include "orange/mandarin_file.hpp"

#include "endian_io.hpp"
#include "orange/compression.hpp"
#include "orange/crypto.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

namespace orange {
namespace {

constexpr std::size_t COMPRESSED_HEADER_SIZE = 24u;

} // namespace

void MandarinSlicesQueue::enqueue(std::uint8_t item) {
    queue_.push(item);
    total_length_ += item;
}

std::uint32_t MandarinSlicesQueue::dequeue() {
    if (queue_.empty()) {
        throw std::out_of_range("MandarinSlicesQueue is empty.");
    }
    const std::uint8_t item = queue_.front();
    queue_.pop();
    total_length_ -= item;
    return item;
}

std::uint32_t MandarinSlicesQueue::dequeue_shifted() {
    return dequeue() << shift_;
}

MandarinHeader::MandarinHeader(MandarinFileFlavor expected_flavor) noexcept
    : data_{MAGIC, 0x2u, static_cast<std::uint32_t>(expected_flavor), 0u}, expected_flavor_(expected_flavor) {}

void MandarinHeader::set_data(std::span<const std::uint8_t> raw) {
    if (raw.size() < SIZE) {
        throw std::runtime_error("Mandarin header buffer is too short.");
    }
    for (std::size_t i = 0; i < data_.size(); ++i) {
        data_[i] = detail::read_le32(raw, i * sizeof(std::uint32_t));
    }
    check_integrity();
}

std::array<std::uint8_t, MandarinHeader::SIZE> MandarinHeader::to_bytes() const noexcept {
    std::array<std::uint8_t, SIZE> out{};
    for (std::size_t i = 0; i < data_.size(); ++i) {
        detail::write_le32(out, i * sizeof(std::uint32_t), data_[i]);
    }
    return out;
}

void MandarinHeader::check_integrity() const {
    if (magic_number() != MAGIC) {
        throw std::runtime_error("Invalid file magic number.");
    }
    if (encryption_type() != static_cast<std::uint32_t>(expected_flavor_)) {
        throw std::runtime_error("Invalid file encryption type.");
    }
}

std::int64_t MandarinFooter::decrypted_data_length() const noexcept {
    const std::size_t n = data_.size();
    return static_cast<std::int64_t>(
        static_cast<std::uint64_t>(data_[n - 3u]) | (static_cast<std::uint64_t>(data_[n - 2u]) << 32u));
}

void MandarinFooter::set_decrypted_data_length(std::int64_t length) noexcept {
    const auto bits = static_cast<std::uint64_t>(length);
    const std::size_t n = data_.size();
    data_[n - 3u] = static_cast<std::uint32_t>(bits & 0xFFFFFFFFull);
    data_[n - 2u] = static_cast<std::uint32_t>(bits >> 32u);
}

void MandarinFooter::set_data(std::span<const std::uint8_t> raw) {
    if (raw.size() < SIZE) {
        throw std::runtime_error("Mandarin footer buffer is too short.");
    }
    for (std::size_t i = 0; i < data_.size(); ++i) {
        data_[i] = detail::read_le32(raw, i * sizeof(std::uint32_t));
    }
}

std::array<std::uint8_t, MandarinFooter::SIZE> MandarinFooter::to_bytes() const noexcept {
    std::array<std::uint8_t, SIZE> out{};
    for (std::size_t i = 0; i < data_.size(); ++i) {
        detail::write_le32(out, i * sizeof(std::uint32_t), data_[i]);
    }
    return out;
}

void MandarinFooter::generate_salt() {
    std::array<std::uint8_t, SALT_SIZE> salt{};
    random_bytes(salt);
    for (std::size_t i = 0; i < SALT_SIZE / sizeof(std::uint32_t); ++i) {
        data_[i] = detail::read_le32(salt, i * sizeof(std::uint32_t));
    }
}

MandarinFile::MandarinFile(const MandarinDeencryptor& deencryptor, MandarinFileFlavor flavor) noexcept
    : deencryptor_(&deencryptor), flavor_(flavor), header_(flavor) {}

void MandarinFile::try_set_file_data(std::span<const std::uint8_t> raw) {
    if (raw.size() < MandarinHeader::SIZE + MandarinFooter::SIZE) {
        throw std::runtime_error("File is smaller than Mandarin header and footer.");
    }
    header_.set_data(raw.first(MandarinHeader::SIZE));
    const std::size_t data_len = raw.size() - (MandarinHeader::SIZE + MandarinFooter::SIZE);
    const auto data_span = raw.subspan(MandarinHeader::SIZE, data_len);
    data_.assign(data_span.begin(), data_span.end());
    footer_.set_data(raw.subspan(raw.size() - MandarinFooter::SIZE, MandarinFooter::SIZE));
}

void MandarinFile::set_file_data(std::span<const std::uint8_t> raw, bool encrypted_files_only) {
    is_encrypted_ = false;
    try {
        try_set_file_data(raw);
        is_encrypted_ = true;
    } catch (...) {
        if (encrypted_files_only) {
            return;
        }
        header_ = MandarinHeader(flavor_);
        footer_ = MandarinFooter();
        data_.assign(raw.begin(), raw.end());
        footer_.set_decrypted_data_length(static_cast<std::int64_t>(data_.size()));
    }
}

std::vector<std::uint8_t> MandarinFile::get_file_data() {
    footer_.generate_salt();
    const auto hdr_bytes = header_.to_bytes();
    const auto ftr_bytes = footer_.to_bytes();

    const std::size_t total = hdr_bytes.size() + data_.size() + ftr_bytes.size();
    if ((total % sizeof(std::uint32_t)) != 0u) {
        throw std::runtime_error("Mandarin file data length must be a multiple of 4 bytes to sign.");
    }

    std::vector<std::uint8_t> out;
    out.reserve(total);
    out.insert(out.end(), hdr_bytes.begin(), hdr_bytes.end());
    out.insert(out.end(), data_.begin(), data_.end());
    out.insert(out.end(), ftr_bytes.begin(), ftr_bytes.end());

    const std::size_t word_count = (out.size() / sizeof(std::uint32_t)) - 1u;
    std::vector<std::uint32_t> words(word_count);
    for (std::size_t i = 0; i < word_count; ++i) {
        words[i] = detail::read_le32(out, i * sizeof(std::uint32_t));
    }
    const std::uint32_t sig = MandarinDeencryptor::murmur3_32(words, 0xFFFFFFFFu);
    detail::write_le32(out, out.size() - sizeof(std::uint32_t), sig);
    footer_.set_signature(sig);
    return out;
}

bool MandarinFile::is_compression_allowed() const noexcept {
    return header_.encryption_type() == static_cast<std::uint32_t>(MandarinFileFlavor::Compressible);
}

std::vector<std::uint8_t> MandarinFile::decompress_data(std::span<const std::uint8_t> compressed_data) {
    if (compressed_data.size() < COMPRESSED_HEADER_SIZE) {
        throw std::runtime_error("Compressed Mandarin block is too short.");
    }
    const std::uint64_t expected_len = detail::read_le64(compressed_data, 16u);
    std::size_t max_len = DEFAULT_MAX_DECOMPRESSED_BYTES;
    if (expected_len > 0u && expected_len < DEFAULT_MAX_DECOMPRESSED_BYTES) {
        max_len = expected_len;
    }
    return deflate_decompress_raw(compressed_data.subspan(COMPRESSED_HEADER_SIZE), max_len);
}

std::vector<std::uint8_t> MandarinFile::compress_data(std::span<const std::uint8_t> decompressed_data) {
    const auto compressed = deflate_compress_raw(decompressed_data);
    const std::uint64_t compressed_size = compressed.size();

    std::vector<std::uint8_t> out(COMPRESSED_HEADER_SIZE + compressed.size());
    detail::write_le64(out, 0u, compressed_size + 0x10u);
    detail::write_le32(out, 8u, 1u);
    detail::write_le32(out, 12u, static_cast<std::uint32_t>(compressed_size));
    detail::write_le64(out, 16u, decompressed_data.size());
    std::copy(compressed.begin(), compressed.end(), out.begin() + static_cast<std::ptrdiff_t>(COMPRESSED_HEADER_SIZE));
    return out;
}

void MandarinFile::decrypt_file(std::uint64_t user_id) {
    const std::int64_t raw_len = footer_.decrypted_data_length();
    if (raw_len < 0 || raw_len > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max())) {
        throw std::runtime_error("Invalid decrypted data length in Mandarin footer.");
    }
    if (static_cast<std::size_t>(raw_len) > DEFAULT_MAX_DECOMPRESSED_BYTES) {
        throw std::runtime_error("Decrypted data length exceeds safety limit.");
    }

    std::vector<std::uint8_t> decrypted(static_cast<std::size_t>(raw_len));
    deencryptor_->decrypt_data(decrypted, data_, user_id);
    if (is_compression_allowed()) {
        decrypted = decompress_data(decrypted);
    }
    data_ = std::move(decrypted);
    is_encrypted_ = false;
}

void MandarinFile::encrypt_file(std::uint64_t user_id) {
    std::vector<std::uint8_t> payload = data_;
    if (is_compression_allowed()) {
        payload = compress_data(payload);
        footer_.set_decrypted_data_length(static_cast<std::int64_t>(payload.size()));
    } else {
        footer_.set_decrypted_data_length(static_cast<std::int64_t>(payload.size()));
    }
    data_ = deencryptor_->encrypt_data(payload, user_id);
    is_encrypted_ = true;
}

std::pair<std::uint64_t, std::uint64_t> MandarinFile::state_and_target_mask() const {
    const std::int64_t raw_len = footer_.decrypted_data_length();
    if (raw_len < 0 || raw_len > static_cast<std::int64_t>(std::numeric_limits<std::uint32_t>::max())) {
        throw std::runtime_error("Invalid decrypted data length in Mandarin footer.");
    }
    const std::uint64_t state = deencryptor_->calculate_state_for_user_id(static_cast<std::uint32_t>(raw_len));
    const std::uint64_t mask = MandarinDeencryptor::calculate_target_mask(data_);
    return {state, mask};
}

} // namespace orange
