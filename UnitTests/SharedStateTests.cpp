// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Common/PlatformDetection.h"
#include "Core/Log.h"
#include "ECS/Ecs.h"
#include "EcsTestTypes.h"

#include <doctest.h>

#include <bit>

#if PRIMAL_PLATFORM_WINDOWS
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace
{

class DynamicLibrary
{
  public:
    explicit DynamicLibrary(const char *path)
    {
#if PRIMAL_PLATFORM_WINDOWS
        _handle = ::LoadLibraryA(path);
#else
        _handle = ::dlopen(path, RTLD_NOW | RTLD_LOCAL);
#endif
    }

    ~DynamicLibrary()
    {
#if PRIMAL_PLATFORM_WINDOWS
        if (_handle)
        {
            ::FreeLibrary(_handle);
        }
#else
        if (_handle)
        {
            ::dlclose(_handle);
        }
#endif
    }

    DynamicLibrary(const DynamicLibrary &) = delete;
    auto operator=(const DynamicLibrary &) -> DynamicLibrary & = delete;
    DynamicLibrary(DynamicLibrary &&) = delete;
    auto operator=(DynamicLibrary &&) -> DynamicLibrary & = delete;

    [[nodiscard]] auto is_valid() const -> bool
    {
        return _handle != nullptr;
    }

    template <typename Function>
    [[nodiscard]] auto function(const char *name) const -> Function
    {
#if PRIMAL_PLATFORM_WINDOWS
        return std::bit_cast<Function>(::GetProcAddress(_handle, name));
#else
        return std::bit_cast<Function>(::dlsym(_handle, name));
#endif
    }

  private:
#if PRIMAL_PLATFORM_WINDOWS
    HMODULE _handle{nullptr};
#else
    void *_handle{nullptr};
#endif
};

}

TEST_CASE("a dynamically loaded library shares the engine log state")
{
    using set_log_level_function = auto (*)(primal::log::Level)->void;

#if PRIMAL_PLATFORM_WINDOWS
    const DynamicLibrary library{"PrimalTestEngineState.dll"};
#else
    const DynamicLibrary library{PRIMAL_TEST_PLUGIN_PATH};
#endif
    REQUIRE(library.is_valid());

    const auto set_log_level{library.function<set_log_level_function>("set_engine_log_level")};
    REQUIRE(set_log_level);

    const auto original_level{primal::log::level()};
    set_log_level(primal::log::Level::warning);
    CHECK(primal::log::level() == primal::log::Level::warning);
    set_log_level(original_level);
    CHECK(primal::log::level() == original_level);
}

TEST_CASE("a dynamically loaded library gets the same component id for a type")
{
    using ecs_shared_component_id_function = auto (*)()->u32;

#if PRIMAL_PLATFORM_WINDOWS
    const DynamicLibrary library{"PrimalTestEngineState.dll"};
#else
    const DynamicLibrary library{PRIMAL_TEST_PLUGIN_PATH};
#endif
    REQUIRE(library.is_valid());

    const auto ecs_shared_component_id{library.function<ecs_shared_component_id_function>("ecs_shared_component_id")};
    REQUIRE(ecs_shared_component_id);
    const u32 from_plugin{ecs_shared_component_id()};
    CHECK(from_plugin == primal::ecs::component_id<ecs_tests::SharedComponent>());
}
