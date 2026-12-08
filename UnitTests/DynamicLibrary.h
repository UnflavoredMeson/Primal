// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "Common/PlatformDetection.h"

#include <bit>

#if PRIMAL_PLATFORM_WINDOWS
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace primal::test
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
