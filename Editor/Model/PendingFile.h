// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#pragma once
#include <cstddef>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <span>

namespace primal::editor::model
{

// A new file that lies next to the one it will replace, so that a crash or a full disk never leaves half a file. Files
// that belong together are all written first and committed after that.
class PendingFile
{
  public:
    // Writes "<file>.tmp" from the parts, one after the other. Makes the folder when it is missing. A failure is
    // logged.
    [[nodiscard]] static auto write(std::filesystem::path file, std::initializer_list<std::span<const std::byte>> parts)
        -> std::optional<PendingFile>;

    PendingFile(const PendingFile &) = delete;
    auto operator=(const PendingFile &) -> PendingFile & = delete;
    PendingFile(PendingFile &&other) noexcept;
    auto operator=(PendingFile &&) -> PendingFile & = delete;
    // Removes the new file when it wasn't committed.
    ~PendingFile();

    // Puts the new file in the place of the old one. The old one is untouched when that fails, which is logged.
    [[nodiscard]] auto commit() -> bool;

    // All of them, or none: when one fails, the old files are put back.
    [[nodiscard]] static auto commit_all(std::span<PendingFile> files) -> bool;

  private:
    PendingFile(std::filesystem::path file, std::filesystem::path temporary);

    std::filesystem::path _file;
    std::filesystem::path _temporary; // empty when there is nothing left to do
};

}
