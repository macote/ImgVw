#pragma once

enum class SlideShowMode
{
    Sequential,
    Random,
};

enum class SlideShowNavigation
{
    None,
    Sequential,
    Random,
};

class SlideShowStateMachine final
{
  public:
    static constexpr unsigned int kDefaultInterval = 1750;
    static constexpr unsigned int kIntervalStep = 125;
    static constexpr unsigned int kMaximumInterval = 10000;

    static constexpr unsigned int ValidatedInterval(unsigned int value)
    {
        return value >= kIntervalStep && value <= kMaximumInterval && value % kIntervalStep == 0
                   ? value
                   : kDefaultInterval;
    }

    explicit SlideShowStateMachine(unsigned int saved_interval = kDefaultInterval)
        : SlideShowStateMachine(ValidatedInterval(saved_interval), kIntervalStep, kMaximumInterval, kIntervalStep)
    {
    }

    SlideShowStateMachine(unsigned int initial_interval, unsigned int minimum_interval, unsigned int maximum_interval,
                          unsigned int interval_step)
        : interval_(initial_interval), minimum_interval_(minimum_interval), maximum_interval_(maximum_interval),
          interval_step_(interval_step)
    {
    }

    bool Start(SlideShowMode mode)
    {
        mode_ = mode;
        const auto changed = !running_;
        running_ = true;
        return changed;
    }

    bool Stop()
    {
        const auto changed = running_;
        running_ = false;
        waiting_for_image_ = false;
        needs_initial_advance_ = false;
        return changed;
    }

    SlideShowNavigation OnTimer() const
    {
        if (!running_ || waiting_for_image_)
        {
            return SlideShowNavigation::None;
        }
        return mode_ == SlideShowMode::Random ? SlideShowNavigation::Random : SlideShowNavigation::Sequential;
    }

    void OnDisplaySelection(bool has_item, bool ready_or_error)
    {
        waiting_for_image_ = has_item && !ready_or_error;
        needs_initial_advance_ = !has_item && running_ && mode_ == SlideShowMode::Random;
        if (has_item)
        {
            needs_initial_advance_ = false;
        }
    }

    bool OnImageReady()
    {
        if (!waiting_for_image_)
        {
            return false;
        }
        waiting_for_image_ = false;
        return true;
    }

    bool CanIncreaseSpeed() const
    {
        return interval_ > minimum_interval_;
    }

    bool CanDecreaseSpeed() const
    {
        return interval_ < maximum_interval_;
    }

    bool IncreaseSpeed()
    {
        if (!CanIncreaseSpeed())
        {
            return false;
        }
        interval_ = interval_ - minimum_interval_ < interval_step_ ? minimum_interval_ : interval_ - interval_step_;
        return true;
    }

    bool DecreaseSpeed()
    {
        if (!CanDecreaseSpeed())
        {
            return false;
        }
        interval_ = maximum_interval_ - interval_ < interval_step_ ? maximum_interval_ : interval_ + interval_step_;
        return true;
    }

    bool running() const
    {
        return running_;
    }
    bool random() const
    {
        return mode_ == SlideShowMode::Random;
    }
    bool waiting_for_image() const
    {
        return waiting_for_image_;
    }
    bool needs_initial_advance() const
    {
        return needs_initial_advance_;
    }
    unsigned int interval() const
    {
        return interval_;
    }
    void SetMode(SlideShowMode mode)
    {
        mode_ = mode;
    }
    void SetWaitingForImage(bool waiting)
    {
        waiting_for_image_ = waiting;
    }
    void SetNeedsInitialAdvance(bool needed)
    {
        needs_initial_advance_ = needed;
    }
    void SetInterval(unsigned int interval)
    {
        interval_ = interval;
    }

  private:
    bool running_{};
    SlideShowMode mode_{SlideShowMode::Sequential};
    bool waiting_for_image_{};
    bool needs_initial_advance_{};
    unsigned int interval_{};
    unsigned int minimum_interval_{};
    unsigned int maximum_interval_{};
    unsigned int interval_step_{};
};
