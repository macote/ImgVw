#pragma once

#include "PlatformPath.h"
#include "SlideShowStateMachine.h"

#include <cstddef>
#include <random>
#include <set>
#include <vector>

struct ImgFileListProgress
{
    std::size_t position{};
    std::size_t total{};
};

class ImgFileList final
{
  public:
    static constexpr std::size_t kRandomIndexPark = static_cast<std::size_t>(-1);

    ImgFileList();
    explicit ImgFileList(unsigned int randomseed);

    void Clear();
    bool Add(const PlatformPath& filepath);
    bool Empty() const;
    std::size_t Size() const;
    PlatformPath CurrentPath() const;
    bool MoveToNext();
    bool MoveToPrevious();
    bool MoveToFirst();
    bool MoveToLast();
    bool MoveTo(const PlatformPath& filepath);
    ImgFileListProgress GetSequentialProgress() const;
    ImgFileListProgress GetSequentialProgress(const PlatformPath& filepath) const;
    void BeginSlideShow(SlideShowMode mode);
    bool AdvanceSlide(SlideShowNavigation navigation);
    void BeginRandomCycle();
    bool MoveToRandom();
    bool MoveToRandomExcluding(const std::vector<PlatformPath>& excluded);
    ImgFileListProgress GetRandomProgress() const;
    bool RemoveCurrent();
    bool RemoveAndSelectNeighbor(const PlatformPath& path);
    std::vector<PlatformPath> PathsFromCurrent() const;
    std::vector<PlatformPath> PreloadPaths(std::size_t limit = static_cast<std::size_t>(-1)) const;
    std::vector<PlatformPath> PreloadFromCurrent() const;

  private:
    std::set<PlatformPath> files_;
    std::set<PlatformPath>::iterator current_{files_.end()};
    std::vector<PlatformPath> random_order_;
    std::size_t random_index_{kRandomIndexPark};
    std::mt19937 random_engine_;
    bool current_pinned_{};
};
