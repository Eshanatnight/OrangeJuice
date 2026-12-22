#include "image_texture.hpp"

#include <stb_image.h>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <GL/gl.h>
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#elif defined(__APPLE__)
#include <OpenGL/gl3.h>
#else
#include <GL/gl.h>
#endif

#include <limits>
#include <utility>

namespace orange::gui {

ImageTexture::~ImageTexture() {
    reset();
}

ImageTexture::ImageTexture(ImageTexture&& other) noexcept
    : texture_id_(std::exchange(other.texture_id_, 0u)), width_(std::exchange(other.width_, 0)),
      height_(std::exchange(other.height_, 0)) {}

ImageTexture& ImageTexture::operator=(ImageTexture&& other) noexcept {
    if (this != &other) {
        reset();
        texture_id_ = std::exchange(other.texture_id_, 0u);
        width_ = std::exchange(other.width_, 0);
        height_ = std::exchange(other.height_, 0);
    }
    return *this;
}

void ImageTexture::reset() noexcept {
    if (texture_id_ != 0u) {
        const GLuint id = texture_id_;
        glDeleteTextures(1, &id);
        texture_id_ = 0u;
    }
    width_ = 0;
    height_ = 0;
}

bool ImageTexture::upload_rgba(const std::uint8_t* pixels, int width, int height) {
    if (pixels == nullptr || width <= 0 || height <= 0) {
        return false;
    }
    reset();
    GLuint id = 0;
    glGenTextures(1, &id);
    if (id == 0u) {
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindTexture(GL_TEXTURE_2D, 0);

    texture_id_ = id;
    width_ = width;
    height_ = height;
    return true;
}

bool ImageTexture::load_from_file(const std::filesystem::path& path) {
    int width = 0;
    int height = 0;
    int channels = 0;
    const std::string utf8 = path.string();
    stbi_uc* pixels = stbi_load(utf8.c_str(), &width, &height, &channels, 4);
    if (pixels == nullptr) {
        return false;
    }
    const bool ok = upload_rgba(pixels, width, height);
    stbi_image_free(pixels);
    return ok;
}

bool ImageTexture::load_from_memory(std::span<const std::uint8_t> encoded_bytes) {
    if (encoded_bytes.empty() || encoded_bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        reset();
        return false;
    }
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load_from_memory(
        encoded_bytes.data(), static_cast<int>(encoded_bytes.size()), &width, &height, &channels, 4);
    if (pixels == nullptr) {
        reset();
        return false;
    }
    const bool ok = upload_rgba(pixels, width, height);
    stbi_image_free(pixels);
    return ok;
}

} // namespace orange::gui

#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
