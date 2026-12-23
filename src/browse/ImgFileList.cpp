#include "ImgFileList.h"

#include <algorithm>
#include <iterator>
#include <utility>

ImgFileList::ImgFileList() : random_engine_(std::random_device{}()) {}

ImgFileList::ImgFileList(unsigned int randomseed) : random_engine_(randomseed) {}

void ImgFileList::Clear()
{
    files_.clear();
    current_ = files_.end();
    random_order_.clear();
    random_index_ = kRandomIndexPark;
    current_pinned_ = false;
}

bool ImgFileList::Add(const PlatformPath& filepath)
{
    const auto result = files_.insert(filepath);
    if (!result.second)
    {
        return false;
    }

    if (random_index_ == kRandomIndexPark)
    {
        random_order_.push_back(filepath);
    }
    else
    {
        random_order_.push_back(filepath);
        std::uniform_int_distribution<std::size_t> insertion(random_index_, random_order_.size() - 1);
        const auto insertion_index = static_cast<std::vector<PlatformPath>::difference_type>(insertion(random_engine_));
        std::iter_swap(random_order_.begin() + insertion_index, std::prev(random_order_.end()));
    }
    if (current_ == files_.end() || !current_pinned_)
    {
        current_ = files_.begin();
    }

    return true;
}

bool ImgFileList::Empty() const
{
    return files_.empty();
}

std::size_t ImgFileList::Size() const
{
    return files_.size();
}

PlatformPath ImgFileList::CurrentPath() const
{
    return current_ == files_.end() ? PlatformPath() : *current_;
}

bool ImgFileList::MoveToNext()
{
    if (files_.empty() || std::next(current_) == files_.end())
    {
        return false;
    }

    ++current_;
    current_pinned_ = true;
    return true;
}

bool ImgFileList::MoveToPrevious()
{
    if (files_.empty() || current_ == files_.begin())
    {
        return false;
    }

    --current_;
    current_pinned_ = true;
    return true;
}

bool ImgFileList::MoveToFirst()
{
    if (files_.empty() || current_ == files_.begin())
    {
        return false;
    }

    current_ = files_.begin();
    current_pinned_ = true;
    return true;
}

bool ImgFileList::MoveToLast()
{
    if (files_.empty() || std::next(current_) == files_.end())
    {
        return false;
    }

    current_ = std::prev(files_.end());
    current_pinned_ = true;
    return true;
}

bool ImgFileList::MoveTo(const PlatformPath& filepath)
{
    const auto match = files_.find(filepath);
    if (match == files_.end())
    {
        return false;
    }

    current_ = match;
    current_pinned_ = true;
    return true;
}

ImgFileListProgress ImgFileList::GetSequentialProgress() const
{
    if (current_ == files_.end())
    {
        return {0, files_.size()};
    }

    return {static_cast<std::size_t>(std::distance(files_.begin(), current_)) + 1, files_.size()};
}

ImgFileListProgress ImgFileList::GetSequentialProgress(const PlatformPath& filepath) const
{
    const auto match = files_.find(filepath);
    if (match == files_.end())
    {
        return {0, files_.size()};
    }

    return {static_cast<std::size_t>(std::distance(files_.begin(), match)) + 1, files_.size()};
}

void ImgFileList::BeginSlideShow(SlideShowMode mode)
{
    // A scan may still discover files that sort before the displayed slide.
    current_pinned_ = current_ != files_.end();
    if (mode == SlideShowMode::Random)
    {
        BeginRandomCycle();
    }
}

bool ImgFileList::AdvanceSlide(SlideShowNavigation navigation)
{
    if (Size() < 2)
    {
        return false;
    }
    switch (navigation)
    {
    case SlideShowNavigation::Sequential:
        return MoveToNext() || MoveToFirst();
    case SlideShowNavigation::Random:
        return MoveToRandom();
    default:
        return false;
    }
}

void ImgFileList::BeginRandomCycle()
{
    std::shuffle(random_order_.begin(), random_order_.end(), random_engine_);

    if (current_ == files_.end())
    {
        random_index_ = random_order_.empty() ? kRandomIndexPark : 0;
        return;
    }

    const auto currentpath = *current_;
    const auto match = std::find(random_order_.begin(), random_order_.end(), currentpath);
    if (match != random_order_.end())
    {
        std::iter_swap(random_order_.begin(), match);
        random_index_ = 1;
        return;
    }

    random_index_ = random_order_.empty() ? kRandomIndexPark : 0;
}

bool ImgFileList::MoveToRandom()
{
    return MoveToRandomExcluding({});
}

bool ImgFileList::MoveToRandomExcluding(const std::vector<PlatformPath>& excluded)
{
    if (files_.empty())
    {
        return false;
    }

    if (random_index_ >= random_order_.size())
    {
        PlatformPath last;
        if (random_index_ != kRandomIndexPark && !random_order_.empty())
        {
            last = random_order_.back();
        }

        std::shuffle(random_order_.begin(), random_order_.end(), random_engine_);
        if (random_order_.size() > 1 && last == random_order_.front())
        {
            std::uniform_int_distribution<std::size_t> replacement(1, random_order_.size() - 1);
            const auto replacement_index =
                static_cast<std::vector<PlatformPath>::difference_type>(replacement(random_engine_));
            std::iter_swap(random_order_.begin(), random_order_.begin() + replacement_index);
        }

        random_index_ = 0;
    }

    const auto current_random_index = static_cast<std::vector<PlatformPath>::difference_type>(random_index_);
    const auto next = std::find_if(random_order_.begin() + current_random_index, random_order_.end(),
                                   [&excluded](const PlatformPath& filepath) {
                                       return std::find(excluded.begin(), excluded.end(), filepath) == excluded.end();
                                   });
    if (next == random_order_.end())
    {
        return false;
    }

    std::iter_swap(random_order_.begin() + current_random_index, next);
    current_ = files_.find(random_order_[random_index_]);
    ++random_index_;
    if (current_ == files_.end())
    {
        return false;
    }

    current_pinned_ = true;
    return true;
}

ImgFileListProgress ImgFileList::GetRandomProgress() const
{
    if (random_index_ == kRandomIndexPark)
    {
        return {0, random_order_.size()};
    }

    return {std::min(random_index_, random_order_.size()), random_order_.size()};
}

bool ImgFileList::RemoveAndSelectNeighbor(const PlatformPath& path)
{
    if (!MoveTo(path))
    {
        return false;
    }
    RemoveCurrent();
    if (!files_.empty() && current_ == files_.end())
    {
        MoveToPrevious();
    }
    return true;
}

bool ImgFileList::RemoveCurrent()
{
    if (current_ == files_.end())
    {
        return false;
    }

    const auto removed = *current_;
    current_ = files_.erase(current_);
    const auto randommatch = std::find(random_order_.begin(), random_order_.end(), removed);
    if (randommatch != random_order_.end())
    {
        const auto removedindex = static_cast<std::size_t>(std::distance(random_order_.begin(), randommatch));
        random_order_.erase(randommatch);
        if (random_index_ != kRandomIndexPark && removedindex < random_index_)
        {
            --random_index_;
        }
    }
    if (files_.empty())
    {
        current_pinned_ = false;
    }

    return true;
}

std::vector<PlatformPath> ImgFileList::PathsFromCurrent() const
{
    std::vector<PlatformPath> paths;
    if (files_.empty())
    {
        return paths;
    }

    const auto start = current_ == files_.end() ? files_.begin() : current_;
    paths.insert(paths.end(), start, files_.end());
    paths.insert(paths.end(), files_.begin(), start);
    return paths;
}

std::vector<PlatformPath> ImgFileList::PreloadPaths(std::size_t limit) const
{
    std::vector<PlatformPath> paths;
    if (files_.size() < 2)
    {
        return paths;
    }

    const auto count = (std::min)(limit, files_.size() - 1);
    paths.reserve(count);
    auto forward = current_ == files_.end() ? files_.begin() : current_;
    auto backward = forward;
    // Walk only as far as the caller needs, alternating next, previous, next with wraparound.
    while (paths.size() < count)
    {
        if (paths.size() % 3 == 1)
        {
            if (backward == files_.begin())
            {
                backward = files_.end();
            }
            paths.push_back(*--backward);
        }
        else
        {
            if (++forward == files_.end())
            {
                forward = files_.begin();
            }
            paths.push_back(*forward);
        }
    }
    return paths;
}

std::vector<PlatformPath> ImgFileList::PreloadFromCurrent() const
{
    auto paths = PreloadPaths();
    if (!files_.empty())
    {
        paths.insert(paths.begin(), current_ == files_.end() ? *files_.begin() : *current_);
    }
    return paths;
}
