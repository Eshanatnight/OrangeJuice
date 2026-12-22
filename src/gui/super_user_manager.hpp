#pragma once

#include <chrono>
#include <cstdint>

namespace orange::gui {

class SuperUserManager {
public:
    using Clock = std::chrono::steady_clock;

    explicit SuperUserManager(
        std::chrono::milliseconds window = std::chrono::milliseconds(500), std::uint32_t threshold = 3) noexcept
        : window_(window), threshold_(threshold) {}

    [[nodiscard]] bool is_super_user() const noexcept { return is_super_user_; }
    void set_super_user(bool value) noexcept { is_super_user_ = value; }

    // Returns true on the click that transitions into SuperUser mode.
    [[nodiscard]] bool register_click(Clock::time_point now = Clock::now()) noexcept {
        if (is_super_user_) {
            return false;
        }
        if (clicks_ > 0u && (now - last_click_) > window_) {
            clicks_ = 0u;
        }
        last_click_ = now;
        ++clicks_;
        if (clicks_ >= threshold_) {
            is_super_user_ = true;
            clicks_ = 0u;
            return true;
        }
        return false;
    }

private:
    std::chrono::milliseconds window_;
    std::uint32_t threshold_;
    std::uint32_t clicks_ = 0;
    Clock::time_point last_click_{};
    bool is_super_user_ = false;
};

} // namespace orange::gui
