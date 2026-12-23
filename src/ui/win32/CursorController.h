#pragma once

#include "CursorIdlePolicy.h"

#include <windows.h>

class CursorController final : public CursorIdlePolicy
{
  public:
    bool SetCaptured(bool captured)
    {
        if (captured_ == captured)
        {
            return false;
        }
        captured_ = captured;
        return true;
    }

    CursorActivityActions OnMouseMove(const POINTS& point, LONGLONG counter)
    {
        if (!has_last_point_)
        {
            last_point_ = point;
            has_last_point_ = true;
            return {};
        }
        if (last_point_.x == point.x && last_point_.y == point.y)
        {
            return {};
        }

        last_point_ = point;
        return OnActivity(counter);
    }

  private:
    bool captured_{};
    bool has_last_point_{};
    POINTS last_point_{};
};
