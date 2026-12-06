// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#ifdef _MSC_VER
#pragma warning(disable : 4530)
#endif

#include <doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

import primal.jobs;

TEST_SUITE_BEGIN("jobs");

namespace
{

class ScopedJobsEnvironment
{
  public:
    explicit ScopedJobsEnvironment(const char *worker_count)
    {
#ifdef _MSC_VER
        char *value{nullptr};
        size_t size{0};
        if (_dupenv_s(&value, &size, "PRIMAL_JOBS") != 0)
        {
            throw std::runtime_error{"Could not read PRIMAL_JOBS."};
        }
        if (value)
        {
            _original = value;
            std::free(value);
        }
        if (_putenv_s("PRIMAL_JOBS", worker_count) != 0)
        {
            throw std::runtime_error{"Could not set PRIMAL_JOBS."};
        }
#else
        if (const char *const value{std::getenv("PRIMAL_JOBS")})
        {
            _original = value;
        }
        if (::setenv("PRIMAL_JOBS", worker_count, 1) != 0)
        {
            throw std::runtime_error{"Could not set PRIMAL_JOBS."};
        }
#endif
    }

    ~ScopedJobsEnvironment()
    {
#ifdef _MSC_VER
        if (_original)
        {
            _putenv_s("PRIMAL_JOBS", _original->c_str());
        }
        else
        {
            _putenv_s("PRIMAL_JOBS", "");
        }
#else
        if (_original)
        {
            ::setenv("PRIMAL_JOBS", _original->c_str(), 1);
        }
        else
        {
            ::unsetenv("PRIMAL_JOBS");
        }
#endif
    }

    ScopedJobsEnvironment(const ScopedJobsEnvironment &) = delete;
    auto operator=(const ScopedJobsEnvironment &) -> ScopedJobsEnvironment & = delete;
    ScopedJobsEnvironment(ScopedJobsEnvironment &&) = delete;
    auto operator=(ScopedJobsEnvironment &&) -> ScopedJobsEnvironment & = delete;

  private:
    std::optional<std::string> _original;
};

class JobPool
{
  public:
    explicit JobPool(const char *worker_count)
        : _environment{worker_count}
    {
        if (!primal::jobs::initialize())
        {
            throw std::runtime_error{"Could not initialize the job system."};
        }
    }

    ~JobPool()
    {
        primal::jobs::shutdown();
    }

    JobPool(const JobPool &) = delete;
    auto operator=(const JobPool &) -> JobPool & = delete;
    JobPool(JobPool &&) = delete;
    auto operator=(JobPool &&) -> JobPool & = delete;

  private:
    ScopedJobsEnvironment _environment;
};

}

TEST_CASE("submit and wait complete every queued job")
{
    JobPool pool{"2"};
    std::atomic<unsigned> completed{0};
    primal::jobs::Counter counter;
    for (unsigned i{0}; i < 128; ++i)
    {
        const primal::jobs::Lane lane{i % 2 == 0 ? primal::jobs::Lane::frame : primal::jobs::Lane::background};
        primal::jobs::run(counter, [&completed] { completed.fetch_add(1, std::memory_order_relaxed); }, lane);
    }
    primal::jobs::wait(counter);
    CHECK(completed.load(std::memory_order_relaxed) == 128);
    CHECK(counter.is_done());
}

TEST_CASE("a job can submit and wait for nested work")
{
    JobPool pool{"2"};
    std::atomic<unsigned> completed{0};
    primal::jobs::Counter outer;
    primal::jobs::run(
        outer,
        [&completed]
        {
            primal::jobs::Counter inner;
            primal::jobs::run(inner, [&completed] { completed.fetch_add(1, std::memory_order_relaxed); });
            primal::jobs::wait(inner);
            completed.fetch_add(1, std::memory_order_relaxed);
        });
    primal::jobs::wait(outer);
    CHECK(completed.load(std::memory_order_relaxed) == 2);
}

TEST_CASE("shutdown drains nested background work after its workers stop")
{
    JobPool pool{"1"};
    std::atomic<bool> blocker_started{false};
    std::atomic<bool> release_blocker{false};
    std::atomic<bool> blocker_finished{false};
    std::atomic<unsigned> completed{0};
    primal::jobs::Counter blocker;
    primal::jobs::run(
        blocker,
        [&blocker_started, &release_blocker, &blocker_finished]
        {
            blocker_started.store(true, std::memory_order_release);
            while (!release_blocker.load(std::memory_order_acquire))
            {
                std::this_thread::yield();
            }
            blocker_finished.store(true, std::memory_order_release);
        },
        primal::jobs::Lane::background);
    while (!blocker_started.load(std::memory_order_acquire))
    {
        std::this_thread::yield();
    }

    primal::jobs::Counter parent;
    primal::jobs::Counter background;
    primal::jobs::run(
        parent,
        [&release_blocker, &blocker_finished, &completed, &background]
        {
            release_blocker.store(true, std::memory_order_release);
            while (!blocker_finished.load(std::memory_order_acquire))
            {
                std::this_thread::yield();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds{50});

            primal::jobs::run(
                background,
                [&completed]
                {
                    primal::jobs::Counter child;
                    primal::jobs::run(
                        child,
                        [&completed] { completed.fetch_add(1, std::memory_order_relaxed); },
                        primal::jobs::Lane::background);
                    primal::jobs::wait(child);
                    completed.fetch_add(1, std::memory_order_relaxed);
                },
                primal::jobs::Lane::background);
        });

    primal::jobs::shutdown();
    CHECK(blocker.is_done());
    CHECK(parent.is_done());
    CHECK(background.is_done());
    CHECK(completed.load(std::memory_order_relaxed) == 2);
}

TEST_CASE("parallel_for handles empty, single-item and large ranges")
{
    JobPool pool{"2"};
    unsigned empty_calls{0};
    primal::jobs::parallel_for(0u, 64u, [&empty_calls](auto, auto) { ++empty_calls; });
    CHECK(empty_calls == 0);

    std::vector<unsigned> single{0};
    primal::jobs::parallel_for(
        1u,
        64u,
        [&single](auto begin, auto end)
        {
            for (auto index{begin}; index < end; ++index)
            {
                single[index] = 1;
            }
        });
    CHECK(single[0] == 1);

    std::vector<unsigned> values(100'000, 0);
    primal::jobs::parallel_for(
        100'000u,
        256u,
        [&values](auto begin, auto end)
        {
            for (auto index{begin}; index < end; ++index)
            {
                values[index] = 1;
            }
        });
    CHECK(std::all_of(values.begin(), values.end(), [](unsigned value) { return value == 1; }));
}

TEST_CASE("PRIMAL_JOBS=0 runs every job inline")
{
    JobPool pool{"0"};
    CHECK(primal::jobs::worker_count() == 1);
    const std::thread::id caller{std::this_thread::get_id()};
    std::thread::id job_thread;
    primal::jobs::Counter counter;
    primal::jobs::run(counter, [&job_thread] { job_thread = std::this_thread::get_id(); });
    primal::jobs::wait(counter);
    CHECK(job_thread == caller);
}
