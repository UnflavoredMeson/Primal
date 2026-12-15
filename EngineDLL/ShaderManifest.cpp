// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ShaderManifest.h"

#include "Core/Log.h"

#include <charconv>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

namespace
{

struct ParsedLine
{
    std::vector<std::string_view> words;
};

[[nodiscard]] auto tokenize(std::string_view line) -> ParsedLine
{
    if (const std::size_t comment{line.find('#')}; comment != std::string_view::npos)
    {
        line = line.substr(0, comment);
    }

    ParsedLine parsed{};
    while (!line.empty())
    {
        const std::size_t first{line.find_first_not_of(" \t\r\n\f\v")};
        if (first == std::string_view::npos)
        {
            break;
        }
        line.remove_prefix(first);
        const std::size_t end{line.find_first_of(" \t\r\n\f\v")};
        parsed.words.emplace_back(line.substr(0, end));
        if (end == std::string_view::npos)
        {
            break;
        }
        line.remove_prefix(end);
    }
    return parsed;
}

[[nodiscard]] auto shader_type(const std::string_view name) -> std::optional<primal::graphics::ShaderType::Type>
{
    using primal::graphics::ShaderType;
    if (name == "vertex")
    {
        return ShaderType::vertex;
    }
    if (name == "hull")
    {
        return ShaderType::hull;
    }
    if (name == "domain")
    {
        return ShaderType::domain;
    }
    if (name == "geometry")
    {
        return ShaderType::geometry;
    }
    if (name == "pixel")
    {
        return ShaderType::pixel;
    }
    if (name == "compute")
    {
        return ShaderType::compute;
    }
    if (name == "amplification")
    {
        return ShaderType::amplification;
    }
    if (name == "mesh")
    {
        return ShaderType::mesh;
    }
    return std::nullopt;
}

auto log_manifest_error(const std::filesystem::path &path, const std::size_t line, const std::string_view message)
    -> void
{
    primal::log::error(primal::log::Category::tools, "{}({}): error: {}", path.string(), line, message);
}

struct GroupState
{
    ShaderManifestGroup group;
    std::size_t line{0};
    bool valid{true};
    bool stage_known{false};
};

}

auto parse_shader_manifest(std::string_view text, const std::filesystem::path &manifest_path)
    -> std::expected<std::vector<ShaderManifestGroup>, ManifestError>
{
    std::vector<ShaderManifestGroup> groups;
    std::unordered_set<std::string> names;
    GroupState current{};
    bool has_current{false};
    bool has_errors{false};

    const auto report_error = [&](const std::size_t line, const std::string_view message)
    {
        has_errors = true;
        log_manifest_error(manifest_path, line, message);
    };
    const auto finish_group = [&]
    {
        if (!has_current)
        {
            return;
        }
        if (current.group.variants.empty())
        {
            report_error(current.line, "group has no variants");
            current.valid = false;
        }
        if (current.valid)
        {
            groups.emplace_back(std::move(current.group));
        }
        current = GroupState{};
        has_current = false;
    };

    std::size_t line_number{0};
    while (!text.empty())
    {
        ++line_number;
        const std::size_t newline{text.find('\n')};
        const std::string_view line{text.substr(0, newline)};
        const ParsedLine parsed{tokenize(line)};
        if (!parsed.words.empty())
        {
            if (parsed.words[0] == "group")
            {
                finish_group();
                current = GroupState{};
                has_current = true;
                current.line = line_number;
                if (parsed.words.size() != 5)
                {
                    current.valid = false;
                    report_error(line_number, "group requires a name, stage, file and entry point");
                }
                else
                {
                    current.group.name = parsed.words[1];
                    current.group.function = parsed.words[4];
                    current.group.file = manifest_path.parent_path() / std::filesystem::path{parsed.words[3]};
                    if (const auto type{shader_type(parsed.words[2])})
                    {
                        current.group.type = *type;
                        current.stage_known = true;
                    }
                    else
                    {
                        current.valid = false;
                        report_error(line_number, "unknown shader stage");
                    }
                    if (!names.emplace(current.group.name).second)
                    {
                        current.valid = false;
                        report_error(line_number, "duplicate group name");
                    }
                }
            }
            else if (parsed.words[0] == "variant")
            {
                if (!has_current)
                {
                    report_error(line_number, "variant appears before the first group");
                }
                else if (parsed.words.size() < 2)
                {
                    current.valid = false;
                    report_error(line_number, "variant requires a key");
                }
                else
                {
                    const std::string_view key_text{parsed.words[1]};
                    u32 key{u32_invalid_id};
                    bool key_valid{true};
                    const bool key_none{key_text == "none"};
                    if (!key_none)
                    {
                        const auto [end, error]{
                            std::from_chars(key_text.data(), key_text.data() + key_text.size(), key)};
                        if (error != std::errc{} || end != key_text.data() + key_text.size())
                        {
                            key_valid = false;
                            current.valid = false;
                            report_error(line_number, "variant key must be a u32 or none");
                        }
                        else if (key == u32_invalid_id)
                        {
                            key_valid = false;
                            current.valid = false;
                            report_error(line_number, "u32_invalid_id must be written as none");
                        }
                    }

                    if (current.stage_known)
                    {
                        const bool vertex{current.group.type == primal::graphics::ShaderType::vertex};
                        if (vertex && key_none)
                        {
                            current.valid = false;
                            report_error(line_number, "vertex variants require numeric keys");
                        }
                        else if (!vertex && !key_none)
                        {
                            current.valid = false;
                            report_error(line_number, "non-vertex variants require the none key");
                        }
                        else if (!vertex && !current.group.variants.empty())
                        {
                            current.valid = false;
                            report_error(line_number, "non-vertex groups have exactly one variant");
                        }
                    }

                    if (key_valid)
                    {
                        for (const ShaderManifestGroup::Variant &variant : current.group.variants)
                        {
                            if (variant.key == key)
                            {
                                current.valid = false;
                                report_error(line_number, "duplicate variant key");
                                break;
                            }
                        }
                    }

                    ShaderManifestGroup::Variant variant{.key = key};
                    bool variant_valid{key_valid};
                    for (std::size_t i{2}; i < parsed.words.size(); ++i)
                    {
                        const std::string_view define{parsed.words[i]};
                        if (define.find('=') == std::string_view::npos)
                        {
                            variant_valid = false;
                            current.valid = false;
                            report_error(line_number, "variant define must be NAME=VALUE");
                        }
                        variant.defines.emplace_back(define);
                    }
                    if (variant_valid)
                    {
                        current.group.variants.emplace_back(std::move(variant));
                    }
                }
            }
            else
            {
                report_error(line_number, "unknown keyword");
            }
        }

        if (newline == std::string_view::npos)
        {
            break;
        }
        text.remove_prefix(newline + 1);
    }
    finish_group();

    if (has_errors)
    {
        return std::unexpected{ManifestError::invalid};
    }
    return groups;
}

auto read_shader_manifest(const std::filesystem::path &manifest)
    -> std::expected<std::vector<ShaderManifestGroup>, ManifestError>
{
    std::ifstream file{manifest, std::ios::binary};
    if (!file)
    {
        primal::log::error(primal::log::Category::tools, "Can't read shader manifest {}", manifest.string());
        return std::unexpected{ManifestError::unreadable};
    }

    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    if (file.bad())
    {
        primal::log::error(primal::log::Category::tools, "Can't read shader manifest {}", manifest.string());
        return std::unexpected{ManifestError::unreadable};
    }
    return parse_shader_manifest(text, manifest);
}
