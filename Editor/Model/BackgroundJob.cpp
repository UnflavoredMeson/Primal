// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "BackgroundJob.h"

#include <utility>

import primal.jobs;

namespace primal::editor::model
{

struct BackgroundJob::Running
{
    std::function<void()> work;
    jobs::Counter counter;
};

BackgroundJob::BackgroundJob() noexcept = default;

BackgroundJob::BackgroundJob(std::function<void()> work)
    : _running{std::make_unique<Running>()}
{
    _running->work = std::move(work);
    Running *const running{_running.get()};
    jobs::run(running->counter, [running] { running->work(); }, jobs::Lane::background);
}

BackgroundJob::BackgroundJob(BackgroundJob &&) noexcept = default;

auto BackgroundJob::operator=(BackgroundJob &&other) noexcept -> BackgroundJob &
{
    if (this != &other)
    {
        wait();
        _running = std::move(other._running);
    }
    return *this;
}

BackgroundJob::~BackgroundJob()
{
    wait();
}

auto BackgroundJob::is_done() const -> bool
{
    return !_running || _running->counter.is_done();
}

auto BackgroundJob::wait() -> void
{
    if (_running)
    {
        jobs::wait(_running->counter);
    }
}

}
