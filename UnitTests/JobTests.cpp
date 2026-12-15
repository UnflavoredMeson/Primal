// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"

#ifdef _MSC_VER
#pragma warning(disable : 4530)
#endif

#if PRIMAL_PLATFORM_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

#include <doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

import primal.jobs;

TEST_SUITE_BEGIN("jobs");

namespace
{

auto process_cpu_seconds() -> double
{
#if PRIMAL_PLATFORM_WINDOWS
    FILETIME creation_time{};
    FILETIME exit_time{};
    FILETIME kernel_time{};
    FILETIME user_time{};
    if (!::GetProcessTimes(::GetCurrentProcess(), &creation_time, &exit_time, &kernel_time, &user_time))
    {
        return -1.0;
    }
    ULARGE_INTEGER kernel_ticks{};
    kernel_ticks.LowPart = kernel_time.dwLowDateTime;
    kernel_ticks.HighPart = kernel_time.dwHighDateTime;
    ULARGE_INTEGER user_ticks{};
    user_ticks.LowPart = user_time.dwLowDateTime;
    user_ticks.HighPart = user_time.dwHighDateTime;
    return static_cast<double>(kernel_ticks.QuadPart + user_ticks.QuadPart) / 10'000'000.0;
#else
    return static_cast<double>(std::clock()) / CLOCKS_PER_SEC;
#endif
}

class ScopedJobsEnvironment
{
  public:
    explicit ScopedJobsEnvironment(const char *worker_count)
    {
#if PRIMAL_PLATFORM_WINDOWS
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
#if PRIMAL_PLATFORM_WINDOWS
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

TEST_CASE("an idle worker wakes to run submitted work")
{
    JobPool pool{"1"};
    std::this_thread::sleep_for(std::chrono::milliseconds{10});

    std::atomic<unsigned> worker{0};
    primal::jobs::Counter counter;
    primal::jobs::run(counter, [&worker] { worker.store(primal::jobs::worker_index(), std::memory_order_release); });

    const auto deadline{std::chrono::steady_clock::now() + std::chrono::seconds{1}};
    while (worker.load(std::memory_order_acquire) == 0 && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::yield();
    }
    CHECK(worker.load(std::memory_order_acquire) == 1);
    primal::jobs::wait(counter);
}

TEST_CASE("idle workers sleep after a bounded spin")
{
    JobPool pool{"2"};
    const auto wall_start{std::chrono::steady_clock::now()};
    const double cpu_start{process_cpu_seconds()};
    std::this_thread::sleep_for(std::chrono::milliseconds{250});
    const double cpu_end{process_cpu_seconds()};
    const double wall_seconds{std::chrono::duration<double>(std::chrono::steady_clock::now() - wall_start).count()};
    REQUIRE(cpu_start >= 0.0);
    REQUIRE(cpu_end >= cpu_start);
    const double cpu_seconds{cpu_end - cpu_start};
    const double cpu_percent{100.0 * cpu_seconds / wall_seconds};

    INFO("idle job system used " << cpu_percent << "% of one CPU during the sample");
    CHECK(cpu_percent < 10.0);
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
