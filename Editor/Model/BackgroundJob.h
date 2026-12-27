// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include <functional>
#include <memory>

namespace primal::editor::model
{

// Work that takes longer than a frame may, in a job of the background lane. What the work captures by reference has to
// outlive it: declare the job after that, since its destructor waits.
class BackgroundJob
{
  public:
    BackgroundJob() noexcept; // no work, which is done
    explicit BackgroundJob(std::function<void()> work);
    BackgroundJob(const BackgroundJob &) = delete;
    auto operator=(const BackgroundJob &) -> BackgroundJob & = delete;
    BackgroundJob(BackgroundJob &&) noexcept;
    auto operator=(BackgroundJob &&) noexcept -> BackgroundJob &;
    ~BackgroundJob();

    [[nodiscard]] auto is_done() const -> bool;
    auto wait() -> void;

  private:
    struct Running;
    std::unique_ptr<Running> _running;
};

}
