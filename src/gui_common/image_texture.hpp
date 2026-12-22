#pragma once

#include <cstdint>
#include <filesystem>
#include <span>

namespace orange::gui {

class ImageTexture {
public:
    ImageTexture() = default;
    ~ImageTexture();

    ImageTexture(const ImageTexture&) = delete;
    ImageTexture& operator=(const ImageTexture&) = delete;
    ImageTexture(ImageTexture&& other) noexcept;
    ImageTexture& operator=(ImageTexture&& other) noexcept;

    [[nodiscard]] bool load_from_file(const std::filesystem::path& path);
    [[nodiscard]] bool load_from_memory(std::span<const std::uint8_t> encoded_bytes);
    void reset() noexcept;

    [[nodiscard]] bool valid() const noexcept { return texture_id_ != 0u; }
    [[nodiscard]] std::uint32_t id() const noexcept { return texture_id_; }
    [[nodiscard]] int width() const noexcept { return width_; }
    [[nodiscard]] int height() const noexcept { return height_; }

private:
    bool upload_rgba(const std::uint8_t* pixels, int width, int height);

    std::uint32_t texture_id_ = 0;
    int width_ = 0;
    int height_ = 0;
};

} // namespace orange::gui
