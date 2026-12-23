#pragma once

#include "ImgFileList.h"

#include <algorithm>
#include <set>
#include <utility>

// One cursor advances across screens. The browser itself stays on the primary display.
class SlideSequence final
{
  public:
    void Start(const ImgFileList& files, std::size_t count)
    {
        visible_.assign(std::max<std::size_t>(1, count), {});
        cursor_ = visible_.front() = files.CurrentPath();
        next_ = 0;
    }

    // Native windows may have changed selection or closed since the last tick.
    void Sync(std::vector<PlatformPath> visible, PlatformPath cursor)
    {
        visible_ = std::move(visible);
        cursor_ = std::move(cursor);
    }

    void RemoveScreen(std::size_t index)
    {
        if (index == 0 || index >= visible_.size())
        {
            return;
        }
        visible_.erase(visible_.begin() + index);
        if (index < next_)
        {
            --next_;
        }
        next_ %= visible_.size();
    }

    std::size_t NextTarget()
    {
        const auto target = next_;
        next_ = (next_ + 1) % visible_.size();
        return target;
    }

    const PlatformPath& Path(std::size_t target) const
    {
        return visible_[target];
    }

    const PlatformPath& Cursor() const
    {
        return cursor_;
    }

    bool Select(ImgFileList& files, std::size_t target, bool random)
    {
        if (files.Empty() || target >= visible_.size())
        {
            return false;
        }
        visible_.front() = files.CurrentPath();
        if (SelectHidden(files, random))
        {
            cursor_ = visible_[target] = files.CurrentPath();
        }
        else if (visible_[target].Empty())
        {
            // Fill surplus screens only after each image has been assigned once.
            visible_[target] = visible_[target % files.Size()];
        }
        else
        {
            // All images are visible. Rotate far enough to change the requested display.
            std::size_t offset = 1;
            while (offset < visible_.size() && visible_[(target + offset) % visible_.size()] == visible_[target])
            {
                ++offset;
            }
            if (offset == visible_.size())
            {
                files.MoveTo(visible_.front());
                return false;
            }
            std::rotate(visible_.begin(), visible_.begin() + offset, visible_.end());
            cursor_ = visible_.back();
        }
        files.MoveTo(visible_.front());
        return true;
    }

  private:
    bool SelectHidden(ImgFileList& files, bool random)
    {
        if (random)
        {
            if (files.Size() <= visible_.size())
            {
                std::set<PlatformPath> shown(visible_.begin(), visible_.end());
                shown.erase(PlatformPath{});
                if (shown.size() == files.Size())
                {
                    return false;
                }
            }
            if (files.MoveToRandomExcluding(visible_))
            {
                return true;
            }
            // Manual changes can leave only visible entries in the remaining shuffle.
            files.BeginRandomCycle();
            return files.MoveToRandomExcluding(visible_);
        }

        files.MoveTo(cursor_);
        const auto limit = std::min(files.Size(), visible_.size() + 1);
        for (std::size_t i = 0; i < limit; ++i)
        {
            if (!files.AdvanceSlide(SlideShowNavigation::Sequential))
            {
                return false;
            }
            if (std::find(visible_.begin(), visible_.end(), files.CurrentPath()) == visible_.end())
            {
                return true;
            }
        }
        return false;
    }

    std::vector<PlatformPath> visible_;
    PlatformPath cursor_;
    std::size_t next_{};
};
