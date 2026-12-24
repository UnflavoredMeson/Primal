// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include <filesystem>
#include <fstream>
#include <string_view>
#include <system_error>

// A folder of its own for one test, whose name the system code page can't hold.
class TestFolder
{
  public:
    TestFolder()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
        std::filesystem::create_directories(_path);
    }
    ~TestFolder()
    {
        std::error_code error{};
        std::filesystem::remove_all(_path, error);
    }
    TestFolder(const TestFolder &) = delete;
    auto operator=(const TestFolder &) -> TestFolder & = delete;
    TestFolder(TestFolder &&) = delete;
    auto operator=(TestFolder &&) -> TestFolder & = delete;

    [[nodiscard]] auto path() const -> const std::filesystem::path &
    {
        return _path;
    }

  private:
    std::filesystem::path _path{
        std::filesystem::temp_directory_path() / std::filesystem::path{u8"primal-editor-\u30d5\u30a9"}};
};

inline auto write_text(const std::filesystem::path &file, const std::string_view text) -> void
{
    std::ofstream{file, std::ios::binary} << text;
}
