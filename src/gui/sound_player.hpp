#pragma once

#include <filesystem>
#include <memory>

namespace orange::gui {

class SoundPlayer {
public:
    SoundPlayer();
    ~SoundPlayer();

    SoundPlayer(const SoundPlayer&) = delete;
    SoundPlayer& operator=(const SoundPlayer&) = delete;
    SoundPlayer(SoundPlayer&&) noexcept;
    SoundPlayer& operator=(SoundPlayer&&) noexcept;

    void play_wav(const std::filesystem::path& wav_path);
    void play_beep();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace orange::gui
