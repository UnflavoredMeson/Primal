// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Core/Log.h"

#if defined(_MSC_VER)
#define PRIMAL_TEST_PLUGIN_EXPORT __declspec(dllexport)
#else
#define PRIMAL_TEST_PLUGIN_EXPORT __attribute__((visibility("default")))
#endif

extern "C" PRIMAL_TEST_PLUGIN_EXPORT auto set_engine_log_level(primal::log::Level level) -> void
{
    primal::log::set_level(level);
}
