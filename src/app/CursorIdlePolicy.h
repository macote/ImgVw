#pragma once

#include <cstdint>

enum class CursorVisibilityAction
{
    None,
    Show,
    Hide,
};

struct CursorActivityActions
{
    CursorVisibilityAction visibility{CursorVisibilityAction::None};
    bool arm_idle_timer{};
    bool cancel_idle_timer{};
    unsigned idle_timer_delay{};
};

class CursorIdlePolicy
{
  public:
    static constexpr unsigned kTimeoutMilliseconds = 1000;

    CursorVisibilityAction SetVisible(bool visible)
    {
        if (!auto_hide_enabled_ && !visible)
        {
            return CursorVisibilityAction::None;
        }
        if (visibility_known_ && visible_ == visible)
        {
            return CursorVisibilityAction::None;
        }
        visibility_known_ = true;
        visible_ = visible;
        return visible ? CursorVisibilityAction::Show : CursorVisibilityAction::Hide;
    }

    CursorVisibilityAction SetAutoHideEnabled(bool enabled)
    {
        auto_hide_enabled_ = enabled;
        if (enabled)
        {
            return CursorVisibilityAction::None;
        }

        idle_timer_armed_ = false;
        return SetVisible(true);
    }

    CursorActivityActions OnActivity(std::int64_t counter)
    {
        last_activity_counter_ = counter;
        if (!auto_hide_enabled_ || idle_timer_armed_)
        {
            return {SetVisible(true), false, false, 0};
        }
        idle_timer_armed_ = true;
        return {SetVisible(true), true, false, 0};
    }

    CursorActivityActions OnIdleTimer(std::int64_t counter, std::int64_t frequency,
                                      unsigned timeout_milliseconds = kTimeoutMilliseconds)
    {
        if (!idle_timer_armed_)
        {
            return {};
        }
        if (frequency <= 0 || counter < last_activity_counter_)
        {
            idle_timer_armed_ = false;
            return {CursorVisibilityAction::None, false, true, 0};
        }

        const auto elapsed_milliseconds = (counter - last_activity_counter_) * 1000 / frequency;
        if (elapsed_milliseconds < timeout_milliseconds)
        {
            return {CursorVisibilityAction::None, true, false,
                    timeout_milliseconds - static_cast<unsigned>(elapsed_milliseconds)};
        }

        idle_timer_armed_ = false;
        return {SetVisible(false), false, true, 0};
    }

    bool CancelIdleTimer()
    {
        const auto was_armed = idle_timer_armed_;
        idle_timer_armed_ = false;
        return was_armed;
    }

  private:
    bool visibility_known_{};
    bool visible_{};
    bool idle_timer_armed_{};
    bool auto_hide_enabled_{true};
    std::int64_t last_activity_counter_{};
};
