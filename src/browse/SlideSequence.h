#pragma once

#include "ImgFileList.h"

#include <algorithm>

// One shared cursor advances across screens. Keep the file list positioned on the primary display.
class SlideSequence final
{
  public:
    void Start(const ImgFileList& files, std::size_t count)
    {
        visible_.assign(std::max<std::size_t>(1, count), {});
        cursor_ = visible_.front() = files.CurrentPath();
        next_ = 0;
    }

    std::size_t NextTarget()
    {
        const auto target = next_;
        next_ = (next_ + 1) % visible_.size();
        return target;
    }

    // If every image is already visible, rotate the displays together instead of replaying the same slide.
    void Rotate(ImgFileList& files)
    {
        visible_.front() = files.CurrentPath();
        std::rotate(visible_.begin(), visible_.begin() + 1, visible_.end());
        cursor_ = visible_.back();
    }

    const PlatformPath& Path(std::size_t target) const
    {
        return visible_[target];
    }

    bool Select(ImgFileList& files, std::size_t target, bool random)
    {
        visible_.front() = files.CurrentPath();
        bool moved = false;
        if (random)
        {
            moved = files.MoveToRandomExcluding(visible_);
            if (!moved)
            {
                // The remaining shuffle entries are already visible on other screens.
                files.BeginRandomCycle();
                moved = files.MoveToRandomExcluding(visible_);
            }
        }
        else
        {
            files.MoveTo(cursor_);
            moved = files.MoveToNext() || files.MoveToFirst();
        }

        // When there are too few images, allow reuse instead of leaving a screen blank.
        if (!moved && files.Size() <= visible_.size())
        {
            moved = !files.Empty();
        }
        if (moved)
        {
            cursor_ = visible_[target] = files.CurrentPath();
        }
        return moved;
    }

    void Restore(ImgFileList& files) const
    {
        files.MoveTo(visible_.front());
    }

  private:
    std::vector<PlatformPath> visible_;
    PlatformPath cursor_;
    std::size_t next_{};
};
