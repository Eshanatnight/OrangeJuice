#include "sound_player.hpp"

#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include <iostream>
#include <utility>

namespace orange::gui {

struct SoundPlayer::Impl {
    ma_engine engine{};
    bool ready = false;

    Impl() { ready = (ma_engine_init(nullptr, &engine) == MA_SUCCESS); }

    ~Impl() {
        if (ready) {
            ma_engine_uninit(&engine);
        }
    }

    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    Impl(Impl&&) = delete;
    Impl& operator=(Impl&&) = delete;
};

SoundPlayer::SoundPlayer() : impl_(std::make_unique<Impl>()) {}
SoundPlayer::~SoundPlayer() = default;
SoundPlayer::SoundPlayer(SoundPlayer&&) noexcept = default;
SoundPlayer& SoundPlayer::operator=(SoundPlayer&&) noexcept = default;

void SoundPlayer::play_wav(const std::filesystem::path& wav_path) {
    if (!impl_ || !impl_->ready) {
        return;
    }
    std::error_code ec;
    if (!std::filesystem::exists(wav_path, ec)) {
        return;
    }
    const std::string utf8 = wav_path.string();
    (void)ma_engine_play_sound(&impl_->engine, utf8.c_str(), nullptr);
}

void SoundPlayer::play_beep() {
    std::cout << '\a' << std::flush;
}

} // namespace orange::gui
