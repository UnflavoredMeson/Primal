// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "TestEditorUiPlatform.h"

#include "Common/PlatformDetection.h"
#include "Platform/Dialogs.h"
#include "Platform/FileActions.h"
#include "Platform/Process.h"

#include <imgui.h>

#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace primal;

namespace
{

auto example_command() -> std::array<char, 256>
{
#if PRIMAL_PLATFORM_WINDOWS
    return {"ping -n 6 127.0.0.1"};
#else
    return {"for i in 1 2 3 4 5; do echo line $i; sleep 1; done"};
#endif
}

struct PanelState
{
    std::vector<std::string> chosen;
    std::string file_result;
    std::array<char, 256> command{example_command()};
    std::optional<platform::Process> process;
    std::vector<std::string> lines;
    std::string process_result;
    bool is_close_asked{false};
};

PanelState panel{};

auto to_utf8(const std::filesystem::path &path) -> std::string
{
    const std::u8string text{path.u8string()};
    return {text.begin(), text.end()};
}

auto shell(const std::string &command) -> platform::ProcessInfo
{
#if PRIMAL_PLATFORM_WINDOWS
    return {.program = "cmd.exe", .arguments = {"/d", "/s", "/c", "\"" + command + "\""}, .verbatim_arguments = true};
#else
    return {.program = "sh", .arguments = {"-c", command}};
#endif
}

auto draw_dialogs(const platform::Window window) -> void
{
    ImGui::SeparatorText("Dialogs");
    const auto keep_one{[](const std::optional<std::filesystem::path> &path)
                        { panel.chosen = {path ? to_utf8(*path) : std::string{"cancelled"}}; }};
    if (ImGui::Button("Open files..."))
    {
        constexpr std::array filters{
            platform::FileFilter{.name = "Images", .pattern = "png;jpg;jpeg"},
            platform::FileFilter{.name = "All files", .pattern = "*"}};
        platform::show_open_files_dialog(
            window,
            filters,
            platform::documents_folder(),
            [](const std::vector<std::filesystem::path> &paths)
            {
                panel.chosen.clear();
                for (const std::filesystem::path &path : paths)
                {
                    panel.chosen.push_back(to_utf8(path));
                }
                if (paths.empty())
                {
                    panel.chosen.emplace_back("cancelled");
                }
            });
    }
    ImGui::SameLine();
    if (ImGui::Button("Open one file..."))
    {
        platform::show_open_file_dialog(window, {}, {}, keep_one);
    }
    ImGui::SameLine();
    if (ImGui::Button("Choose a folder..."))
    {
        platform::show_choose_folder_dialog(window, platform::documents_folder(), keep_one);
    }
    for (const std::string &path : panel.chosen)
    {
        ImGui::BulletText("%s", path.c_str());
    }
}

// In the documents folder, not the temporary one: that can be a file system of its own, whose trash the desktop
// doesn't show.
auto trash_a_new_file() -> void
{
    const std::filesystem::path file{platform::documents_folder() / "Primal trash test.txt"};
    std::error_code error;
    if (std::filesystem::exists(file, error))
    {
        panel.file_result = std::format("{} exists already: remove it first", to_utf8(file));
        return;
    }
    std::ofstream{file} << "Made by EngineTest to try the trash. Safe to delete.\n";
    const auto result{platform::move_to_trash(file)};
    panel.file_result = std::format("{}: {}", to_utf8(file), result ? "in the trash" : "NOT moved to the trash");
}

auto draw_files() -> void
{
    ImGui::SeparatorText("Files");
    ImGui::Text("Documents: %s", to_utf8(platform::documents_folder()).c_str());
    ImGui::Text("Settings: %s", to_utf8(platform::user_config_folder()).c_str());
    if (ImGui::Button("Make a file and trash it"))
    {
        trash_a_new_file();
    }
    ImGui::SameLine();
    if (ImGui::Button("Show the documents folder"))
    {
        const auto result{platform::show_in_file_manager(platform::documents_folder())};
        panel.file_result = result ? "The file manager was started" : "The file manager could NOT be started";
    }
    if (!panel.file_result.empty())
    {
        ImGui::TextWrapped("%s", panel.file_result.c_str());
    }
}

auto run_command() -> void
{
    panel.lines.clear();
    panel.process.reset();
    auto started{platform::Process::start(shell(panel.command.data()))};
    if (!started)
    {
        panel.process_result = "could NOT be started";
        return;
    }
    panel.process.emplace(std::move(*started));
    panel.process_result = std::format("running, id {}", panel.process->id());
}

auto draw_process() -> void
{
    ImGui::SeparatorText("Program");
    ImGui::InputText("Command", panel.command.data(), panel.command.size());

    const bool is_running{panel.process && panel.process->is_running()};
    if (panel.process)
    {
        for (std::string &line : panel.process->read_lines())
        {
            panel.lines.push_back(std::move(line));
        }
        if (!is_running)
        {
            // Its last lines and its exit code; then it is done with.
            const s32 exit_code{panel.process->wait()};
            for (std::string &line : panel.process->read_lines())
            {
                panel.lines.push_back(std::move(line));
            }
            panel.process.reset();
            panel.process_result = std::format("ended with {}", exit_code);
        }
    }

    ImGui::BeginDisabled(is_running);
    if (ImGui::Button("Run"))
    {
        run_command();
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!is_running);
    ImGui::SameLine();
    if (ImGui::Button("Ask it to close") && panel.process)
    {
        panel.process_result = panel.process->request_close() ? "asked to close" : "nothing to ask: it has no window";
    }
    ImGui::SameLine();
    if (ImGui::Button("Kill") && panel.process)
    {
        panel.process->kill();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextUnformatted(panel.process_result.c_str());

    if (ImGui::BeginChild("Output", {0.f, 140.f}, ImGuiChildFlags_Borders))
    {
        for (const std::string &line : panel.lines)
        {
            ImGui::TextUnformatted(line.c_str());
        }
        if (is_running)
        {
            ImGui::SetScrollHereY(1.f);
        }
    }
    ImGui::EndChild();
}

auto draw_close_question(const platform::Window window) -> void
{
    if (std::exchange(panel.is_close_asked, false))
    {
        ImGui::OpenPopup("Close the window?");
    }
    if (ImGui::BeginPopupModal("Close the window?", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted("The editor will ask here about unsaved changes.");
        if (ImGui::Button("Close"))
        {
            window.close();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

}

auto platform_panel::draw(const platform::Window window) -> void
{
    ImGui::SetNextWindowPos({60.f, 200.f}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize({560.f, 460.f}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Platform"))
    {
        draw_dialogs(window);
        draw_files();
        draw_process();
    }
    ImGui::End();
    draw_close_question(window);
}

auto platform_panel::ask_to_close() -> void
{
    panel.is_close_asked = true;
}

auto platform_panel::shutdown() -> void
{
    panel.process.reset();
}
