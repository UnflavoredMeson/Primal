// Copyright (c) Arash Khatami
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once

#include "PlatformDetection.h"

#ifdef _WIN64
#pragma warning(disable : 4530) // disable exception warning
#endif

// C/C++ headers
// NOTE: don't put here any headers that include std::vector or std::deque
#include <assert.h>

#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

#ifndef DISABLE_COPY
#define DISABLE_COPY(T)                                                                                                \
    explicit T(const T &) = delete;                                                                                    \
    auto operator=(const T &)->T & = delete;
#endif

#ifndef DISABLE_MOVE
#define DISABLE_MOVE(T)                                                                                                \
    explicit T(T &&) = delete;                                                                                         \
    auto operator=(T &&)->T & = delete;
#endif

#ifndef DISABLE_COPY_AND_MOVE
#define DISABLE_COPY_AND_MOVE(T) DISABLE_COPY(T) DISABLE_MOVE(T)
#endif

#ifdef _DEBUG
#define DEBUG_OP(x) x
#else
#define DEBUG_OP(x)
#endif

namespace primal
{
constexpr const struct VersionT
{
    const int major{0};
    const int minor{0};
    const int revision{1};
} version;
}

// common headers
#include "../Common/Id.h"
#include "../Utilities/Math.h"
#include "../Utilities/Utilities.h"
#include "PrimitiveTypes.h"
