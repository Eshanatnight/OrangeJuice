#include "orange/compression.hpp"

#include <brotli/decode.h>
#include <brotli/encode.h>
#include <zlib.h>

#include <algorithm>
#include <array>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

namespace orange {
namespace {

constexpr std::size_t CHUNK_SIZE = 16384u;

struct DeflateStreamGuard {
    z_stream stream{};
    bool active = false;

    ~DeflateStreamGuard() {
        if (active) {
            deflateEnd(&stream);
        }
    }
    DeflateStreamGuard() = default;
    DeflateStreamGuard(const DeflateStreamGuard&) = delete;
    DeflateStreamGuard& operator=(const DeflateStreamGuard&) = delete;
    DeflateStreamGuard(DeflateStreamGuard&&) = delete;
    DeflateStreamGuard& operator=(DeflateStreamGuard&&) = delete;
};

struct InflateStreamGuard {
    z_stream stream{};
    bool active = false;

    ~InflateStreamGuard() {
        if (active) {
            inflateEnd(&stream);
        }
    }
    InflateStreamGuard() = default;
    InflateStreamGuard(const InflateStreamGuard&) = delete;
    InflateStreamGuard& operator=(const InflateStreamGuard&) = delete;
    InflateStreamGuard(InflateStreamGuard&&) = delete;
    InflateStreamGuard& operator=(InflateStreamGuard&&) = delete;
};

struct BrotliDecoderDeleter {
    void operator()(BrotliDecoderState* state) const noexcept { BrotliDecoderDestroyInstance(state); }
};

} // namespace

std::vector<std::uint8_t> deflate_compress_raw(std::span<const std::uint8_t> input) {
    if (input.size() > std::numeric_limits<uInt>::max()) {
        throw std::runtime_error("Deflate input exceeds zlib maximum size.");
    }

    DeflateStreamGuard guard;
    // Negative windowBits selects raw Deflate (matching .NET DeflateStream).
    const int init_rc = deflateInit2(&guard.stream, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    if (init_rc != Z_OK) {
        throw std::runtime_error("Failed to initialize zlib deflate stream.");
    }
    guard.active = true;

    guard.stream.next_in = const_cast<Bytef*>(input.data());
    guard.stream.avail_in = static_cast<uInt>(input.size());

    std::vector<std::uint8_t> out;
    std::array<std::uint8_t, CHUNK_SIZE> buffer{};

    int rc = Z_OK;
    do {
        guard.stream.next_out = buffer.data();
        guard.stream.avail_out = static_cast<uInt>(buffer.size());
        rc = deflate(&guard.stream, Z_FINISH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            throw std::runtime_error("zlib deflate compression failed.");
        }
        const std::size_t produced = buffer.size() - guard.stream.avail_out;
        out.insert(out.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(produced));
    } while (rc != Z_STREAM_END);

    return out;
}

std::vector<std::uint8_t> deflate_decompress_raw(std::span<const std::uint8_t> input, std::size_t max_output_bytes) {
    if (input.size() > std::numeric_limits<uInt>::max()) {
        throw std::runtime_error("Deflate input exceeds zlib maximum size.");
    }

    InflateStreamGuard guard;
    const int init_rc = inflateInit2(&guard.stream, -MAX_WBITS);
    if (init_rc != Z_OK) {
        throw std::runtime_error("Failed to initialize zlib inflate stream.");
    }
    guard.active = true;

    guard.stream.next_in = const_cast<Bytef*>(input.data());
    guard.stream.avail_in = static_cast<uInt>(input.size());

    std::vector<std::uint8_t> out;
    std::array<std::uint8_t, CHUNK_SIZE> buffer{};

    int rc = Z_OK;
    do {
        guard.stream.next_out = buffer.data();
        guard.stream.avail_out = static_cast<uInt>(buffer.size());
        rc = inflate(&guard.stream, Z_NO_FLUSH);
        if (rc == Z_STREAM_ERROR || rc == Z_DATA_ERROR || rc == Z_MEM_ERROR || rc == Z_NEED_DICT) {
            throw std::runtime_error("zlib deflate decompression failed.");
        }
        const std::size_t produced = buffer.size() - guard.stream.avail_out;
        if (out.size() > max_output_bytes || produced > max_output_bytes - out.size()) {
            throw std::runtime_error("Decompressed deflate stream exceeds maximum allowed size.");
        }
        out.insert(out.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(produced));
    } while (rc != Z_STREAM_END);

    return out;
}

std::vector<std::uint8_t> brotli_compress(std::span<const std::uint8_t> input) {
    const std::size_t bound = BrotliEncoderMaxCompressedSize(input.size());
    if (bound == 0u && !input.empty()) {
        throw std::runtime_error("Brotli input size overflow.");
    }

    std::vector<std::uint8_t> out(std::max<std::size_t>(bound, 16u));
    std::size_t encoded_size = out.size();
    const BROTLI_BOOL ok = BrotliEncoderCompress(BROTLI_DEFAULT_QUALITY, BROTLI_DEFAULT_WINDOW, BROTLI_MODE_GENERIC,
        input.size(), input.data(), &encoded_size, out.data());
    if (ok != BROTLI_TRUE) {
        throw std::runtime_error("Brotli compression failed.");
    }

    out.resize(encoded_size);
    return out;
}

std::vector<std::uint8_t> brotli_decompress(std::span<const std::uint8_t> input, std::size_t max_output_bytes) {
    std::unique_ptr<BrotliDecoderState, BrotliDecoderDeleter> state(
        BrotliDecoderCreateInstance(nullptr, nullptr, nullptr));
    if (!state) {
        throw std::runtime_error("Failed to create Brotli decoder.");
    }

    std::size_t available_in = input.size();
    const std::uint8_t* next_in = input.data();

    std::vector<std::uint8_t> out;
    std::array<std::uint8_t, CHUNK_SIZE> buffer{};

    BrotliDecoderResult result = BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT;
    while (result == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) {
        std::size_t available_out = buffer.size();
        std::uint8_t* next_out = buffer.data();
        result =
            BrotliDecoderDecompressStream(state.get(), &available_in, &next_in, &available_out, &next_out, nullptr);
        const std::size_t produced = buffer.size() - available_out;
        if (out.size() > max_output_bytes || produced > max_output_bytes - out.size()) {
            throw std::runtime_error("Decompressed Brotli stream exceeds maximum allowed size.");
        }
        out.insert(out.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(produced));
    }

    if (result != BROTLI_DECODER_RESULT_SUCCESS) {
        throw std::runtime_error("Brotli decompression failed.");
    }

    return out;
}

} // namespace orange
