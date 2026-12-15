// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.

// The test runner: doctest's implementation and its main(). The tests are in the other .cpp files of this folder.
#if defined(_WIN32)
#include <objbase.h>
#endif

#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

auto main(const int argc, char **argv) -> int
{
#if defined(_WIN32)
    const HRESULT com_result{CoInitializeEx(nullptr, COINIT_MULTITHREADED)};
    if (FAILED(com_result) && com_result != RPC_E_CHANGED_MODE)
    {
        return 1;
    }
#endif

    doctest::Context context;
    context.applyCommandLine(argc, argv);
    const int result{context.run()};

#if defined(_WIN32)
    if (SUCCEEDED(com_result))
    {
        CoUninitialize();
    }
#endif

    return result;
}
