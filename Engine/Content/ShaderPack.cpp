// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
module;

#include "Common/PrimitiveTypes.h"
#include "Content/ContentToEngine.h"
#include "Core/Log.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

module primal.shader_pack;

namespace primal::content::shader_pack
{
namespace
{

constexpr u64 record_header_size{sizeof(u64) + CompiledShader::hash_length};
static_assert(sizeof(Header) == 16);
static_assert(sizeof(GroupHeader) == 16);
static_assert(std::endian::native == std::endian::little);

auto report_error(const ShaderPackError error, const std::string_view message) -> std::expected<void, ShaderPackError>
{
    log::error(log::Category::content, "{}", message);
    return std::unexpected{error};
}

[[nodiscard]] auto aligned_size(const u64 size) -> std::optional<u64>
{
    constexpr u64 mask{alignment - 1};
    if (size > std::numeric_limits<u64>::max() - mask)
    {
        return std::nullopt;
    }
    return (size + mask) & ~mask;
}

class Reader
{
  public:
    explicit Reader(const std::span<const u8> blob)
        : _blob{blob}
        , _size{static_cast<u64>(blob.size())}
    {
    }

    template <typename T>
    [[nodiscard]] auto read(T &value) -> bool
    {
        if (_offset > _size || sizeof(T) > _size - _offset)
        {
            return false;
        }
        std::memcpy(&value, _blob.data() + static_cast<std::size_t>(_offset), sizeof(T));
        _offset += sizeof(T);
        return true;
    }

    [[nodiscard]] auto take(const u64 size, const u8 *&data) -> bool
    {
        if (_offset > _size || size > _size - _offset)
        {
            return false;
        }
        data = _blob.data() + static_cast<std::size_t>(_offset);
        _offset += size;
        const u64 padding{(alignment - _offset % alignment) % alignment};
        if (padding > _size - _offset)
        {
            return false;
        }
        const auto padding_bytes{_blob.subspan(static_cast<std::size_t>(_offset), static_cast<std::size_t>(padding))};
        if (!std::ranges::all_of(padding_bytes, [](const u8 byte) { return byte == 0; }))
        {
            return false;
        }
        _offset += padding;
        return true;
    }

    [[nodiscard]] auto read_record(const u8 *&record) -> bool
    {
        if (_offset > _size || _size - _offset < record_header_size)
        {
            return false;
        }
        const std::size_t offset{static_cast<std::size_t>(_offset)};
        u64 byte_code_size{0};
        std::memcpy(&byte_code_size, _blob.data() + offset, sizeof(byte_code_size));
        const u64 remaining{_size - _offset};
        if (!byte_code_size || byte_code_size > remaining - record_header_size)
        {
            return false;
        }
        const u64 record_size{record_header_size + byte_code_size};
        const u64 padding{(alignment - record_size % alignment) % alignment};
        if (padding > remaining - record_size)
        {
            return false;
        }
        const auto padding_bytes{
            _blob.subspan(offset + static_cast<std::size_t>(record_size), static_cast<std::size_t>(padding))};
        if (!std::ranges::all_of(padding_bytes, [](const u8 byte) { return byte == 0; }))
        {
            return false;
        }
        record = _blob.data() + offset;
        _offset += record_size + padding;
        return true;
    }

    [[nodiscard]] auto remaining() const -> u64
    {
        return _size - _offset;
    }

  private:
    std::span<const u8> _blob;
    u64 _size;
    u64 _offset{0};
};

[[nodiscard]] auto is_valid_record(const std::span<const u8> record) -> bool
{
    if (record.data() == nullptr || record.size() < record_header_size)
    {
        return false;
    }
    u64 byte_code_size{0};
    std::memcpy(&byte_code_size, record.data(), sizeof(byte_code_size));
    return byte_code_size != 0 && byte_code_size <= std::numeric_limits<u64>::max() - record_header_size &&
           record_header_size + byte_code_size == record.size();
}

[[nodiscard]] auto add_aligned_size(const u64 current, const u64 block_size) -> std::optional<u64>
{
    if (block_size > std::numeric_limits<u64>::max() - current)
    {
        return std::nullopt;
    }
    return aligned_size(current + block_size);
}

auto append_block(std::vector<u8> &output, const void *const data, const u64 size) -> bool
{
    const auto end{add_aligned_size(static_cast<u64>(output.size()), size)};
    if (!end || *end > std::numeric_limits<std::size_t>::max())
    {
        return false;
    }
    const std::size_t offset{output.size()};
    output.resize(static_cast<std::size_t>(*end), 0);
    if (size)
    {
        std::memcpy(output.data() + offset, data, static_cast<std::size_t>(size));
    }
    return true;
}

}

auto read(const std::span<const u8> blob, const graphics::GraphicsPlatform platform, std::vector<Group> &groups)
    -> std::expected<void, ShaderPackError>
{
    groups.clear();
    if (blob.data() != nullptr && reinterpret_cast<std::uintptr_t>(blob.data()) % alignment != 0)
    {
        return report_error(ShaderPackError::misaligned, "Shader pack is not 8-byte aligned");
    }
    if (blob.size() < sizeof(Header) || blob.data() == nullptr)
    {
        return report_error(ShaderPackError::not_a_pack, "Shader pack has no complete header");
    }

    Reader reader{blob};
    Header header{};
    if (!reader.read(header) || header.magic != magic_value)
    {
        return report_error(ShaderPackError::not_a_pack, "Shader pack has an invalid magic value");
    }
    if (header.version != current_version)
    {
        return report_error(ShaderPackError::wrong_version, "Shader pack has an unsupported version");
    }
    constexpr u32 all_platforms_mask{(1u << platform_count) - 1};
    if (!header.group_count || !header.platform_mask || (header.platform_mask & ~all_platforms_mask) ||
        static_cast<u32>(platform) >= platform_count ||
        static_cast<u64>(header.group_count) > reader.remaining() / sizeof(GroupHeader))
    {
        return report_error(ShaderPackError::damaged, "Shader pack has invalid header fields");
    }
    const u32 wanted_platform{static_cast<u32>(platform)};
    if (!(header.platform_mask & (1u << wanted_platform)))
    {
        return report_error(ShaderPackError::platform_missing, "Shader pack does not contain the requested backend");
    }

    std::vector<Group> parsed_groups;
    parsed_groups.reserve(header.group_count);
    for (u32 group_index{0}; group_index < header.group_count; ++group_index)
    {
        GroupHeader group_header{};
        if (!reader.read(group_header) || group_header.type >= std::to_underlying(graphics::ShaderType::count) ||
            !group_header.variant_count || !group_header.name_length || group_header.reserved != 0)
        {
            return report_error(ShaderPackError::damaged, "Shader pack has an invalid group header");
        }

        const u8 *name{nullptr};
        if (!reader.take(group_header.name_length, name) ||
            static_cast<u64>(group_header.variant_count) > reader.remaining() / sizeof(u32))
        {
            return report_error(ShaderPackError::damaged, "Shader pack ends inside a group name or key list");
        }
        Group &group{parsed_groups.emplace_back()};
        group.name.assign(reinterpret_cast<const char *>(name), group_header.name_length);
        group.type = static_cast<graphics::ShaderType::Type>(group_header.type);
        group.keys.resize(group_header.variant_count);
        const u8 *keys{nullptr};
        if (!reader.take(u64{group_header.variant_count} * sizeof(u32), keys))
        {
            return report_error(ShaderPackError::damaged, "Shader pack ends inside a group key list");
        }
        std::memcpy(group.keys.data(), keys, group.keys.size() * sizeof(u32));

        const u32 backend_count{static_cast<u32>(std::popcount(header.platform_mask))};
        const u64 min_record_bytes{u64{group_header.variant_count} * backend_count * record_header_size};
        if (min_record_bytes > reader.remaining())
        {
            return report_error(ShaderPackError::damaged, "Shader pack has too few shader records");
        }
        group.shaders.reserve(group_header.variant_count);
        for (u32 backend{0}; backend < platform_count; ++backend)
        {
            if (!(header.platform_mask & (1u << backend)))
            {
                continue;
            }
            const bool wanted{backend == wanted_platform};
            for (u32 variant{0}; variant < group_header.variant_count; ++variant)
            {
                const u8 *shader{nullptr};
                if (!reader.read_record(shader))
                {
                    return report_error(ShaderPackError::damaged, "Shader pack contains a malformed shader record");
                }
                if (wanted)
                {
                    group.shaders.emplace_back(shader);
                }
            }
        }
    }

    if (reader.remaining())
    {
        return report_error(ShaderPackError::damaged, "Shader pack has trailing data");
    }
    groups = std::move(parsed_groups);
    return {};
}

auto write(const std::span<const GroupData> groups) -> std::vector<u8>
{
    if (groups.empty() || groups.size() > std::numeric_limits<u32>::max())
    {
        return {};
    }

    u32 platform_mask{0};
    for (u32 backend{0}; backend < platform_count; ++backend)
    {
        if (!groups.front().shaders[backend].empty())
        {
            platform_mask |= 1u << backend;
        }
    }
    if (!platform_mask)
    {
        return {};
    }

    u64 output_size{sizeof(Header)};
    for (const GroupData &group : groups)
    {
        if (group.name.empty() || group.name.size() > std::numeric_limits<u32>::max() || group.keys.empty() ||
            group.keys.size() > std::numeric_limits<u32>::max() || group.type >= graphics::ShaderType::count)
        {
            return {};
        }
        auto next_size{add_aligned_size(output_size, sizeof(GroupHeader))};
        if (!next_size)
        {
            return {};
        }
        next_size = add_aligned_size(*next_size, group.name.size());
        if (!next_size || group.keys.size() > std::numeric_limits<u64>::max() / sizeof(u32))
        {
            return {};
        }
        next_size = add_aligned_size(*next_size, group.keys.size() * sizeof(u32));
        if (!next_size)
        {
            return {};
        }
        output_size = *next_size;

        for (u32 backend{0}; backend < platform_count; ++backend)
        {
            const bool included{(platform_mask & (1u << backend)) != 0};
            const std::vector<std::span<const u8>> &records{group.shaders[backend]};
            if (included ? records.size() != group.keys.size() : !records.empty())
            {
                return {};
            }
            for (const std::span<const u8> shader : records)
            {
                if (!is_valid_record(shader))
                {
                    return {};
                }
                next_size = add_aligned_size(output_size, shader.size());
                if (!next_size)
                {
                    return {};
                }
                output_size = *next_size;
            }
        }
    }
    if (output_size > std::numeric_limits<std::size_t>::max())
    {
        return {};
    }

    std::vector<u8> output;
    output.reserve(static_cast<std::size_t>(output_size));
    const Header header{
        .magic = magic_value,
        .version = current_version,
        .group_count = static_cast<u32>(groups.size()),
        .platform_mask = platform_mask,
    };
    if (!append_block(output, &header, sizeof(header)))
    {
        return {};
    }
    for (const GroupData &group : groups)
    {
        const GroupHeader group_header{
            .type = static_cast<u32>(group.type),
            .variant_count = static_cast<u32>(group.keys.size()),
            .name_length = static_cast<u32>(group.name.size()),
            .reserved = 0,
        };
        if (!append_block(output, &group_header, sizeof(group_header)) ||
            !append_block(output, group.name.data(), group.name.size()) ||
            !append_block(output, group.keys.data(), group.keys.size() * sizeof(u32)))
        {
            return {};
        }
        for (u32 backend{0}; backend < platform_count; ++backend)
        {
            for (const std::span<const u8> shader : group.shaders[backend])
            {
                if (!append_block(output, shader.data(), shader.size()))
                {
                    return {};
                }
            }
        }
    }
    assert(output.size() == output_size);
    return output;
}

}
