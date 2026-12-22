#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace orange {

inline constexpr std::size_t DEFAULT_MAX_DECOMPRESSED_BYTES = std::size_t{256} * 1024u * 1024u;

// Raw Deflate (no zlib/gzip header), matching .NET DeflateStream.
// Throws std::runtime_error on compression/decompression failure or size overflow.
[[nodiscard]] std::vector<std::uint8_t> deflate_compress_raw(std::span<const std::uint8_t> input);
[[nodiscard]] std::vector<std::uint8_t> deflate_decompress_raw(
    std::span<const std::uint8_t> input, std::size_t max_output_bytes = DEFAULT_MAX_DECOMPRESSED_BYTES);

// Brotli compression/decompression, matching Mi5hmasH.Compressors.Brotli.
// Throws std::runtime_error on compression/decompression failure or size overflow.
[[nodiscard]] std::vector<std::uint8_t> brotli_compress(std::span<const std::uint8_t> input);
[[nodiscard]] std::vector<std::uint8_t> brotli_decompress(
    std::span<const std::uint8_t> input, std::size_t max_output_bytes = DEFAULT_MAX_DECOMPRESSED_BYTES);

} // namespace orange
