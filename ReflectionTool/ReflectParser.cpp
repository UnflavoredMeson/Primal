// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ReflectParser.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <ranges>
#include <string>
#include <utility>

namespace primal::reflect_tool
{
namespace
{

enum class TokenKind
{
    identifier,
    number,
    literal,
    punctuation,
    directive,
};

struct Token
{
    TokenKind kind;
    std::string_view text;
    std::size_t begin;
    std::size_t end;
    int line;
};

auto identifier_start(const char c) -> bool
{
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

auto identifier_part(const char c) -> bool
{
    return identifier_start(c) || (c >= '0' && c <= '9');
}

auto count_newlines(const std::string_view source, const std::size_t begin, const std::size_t end) -> int
{
    return static_cast<int>(std::ranges::count(source.substr(begin, end - begin), '\n'));
}

auto closing_quote(const std::string_view source, const std::size_t start, const char quote) -> std::size_t
{
    std::size_t i{start + 1};
    while (i < source.size())
    {
        if (source[i] == '\\')
        {
            i = std::min(i + 2, source.size());
        }
        else if (source[i] == quote)
        {
            return i + 1;
        }
        else
        {
            ++i;
        }
    }
    return source.size();
}

auto raw_string_end(const std::string_view source, const std::size_t quote) -> std::size_t
{
    const std::size_t open{source.find('(', quote + 1)};
    if (open == std::string_view::npos)
    {
        return source.size();
    }
    const std::string close{")" + std::string{source.substr(quote + 1, open - quote - 1)} + "\""};
    const std::size_t end{source.find(close, open + 1)};
    return end == std::string_view::npos ? source.size() : end + close.size();
}

auto tokenize(const std::string_view source) -> std::vector<Token>
{
    std::vector<Token> tokens;
    std::size_t i{source.starts_with("\xef\xbb\xbf") ? 3u : 0u};
    int line{1};
    bool line_start{true};
    while (i < source.size())
    {
        const char c{source[i]};
        if (c == '\n')
        {
            ++line;
            ++i;
            line_start = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v')
        {
            ++i;
            continue;
        }
        if (source.substr(i, 2) == "//")
        {
            while (i < source.size() && source[i] != '\n')
            {
                ++i;
            }
            continue;
        }
        if (source.substr(i, 2) == "/*")
        {
            const std::size_t end{source.find("*/", i + 2)};
            const std::size_t stop{end == std::string_view::npos ? source.size() : end + 2};
            for (; i < stop; ++i)
            {
                if (source[i] == '\n')
                {
                    ++line;
                    line_start = true;
                }
            }
            continue;
        }

        const std::size_t begin{i};
        const int token_line{line};
        if (c == '#' && line_start)
        {
            while (i < source.size() && source[i] != '\n')
            {
                if (source[i] == '\\' && i + 1 < source.size() && source[i + 1] == '\n')
                {
                    ++line;
                    i += 2;
                }
                else
                {
                    ++i;
                }
            }
            tokens.push_back(
                {.kind = TokenKind::directive,
                 .text = source.substr(begin, i - begin),
                 .begin = begin,
                 .end = i,
                 .line = token_line});
            line_start = false;
            continue;
        }

        line_start = false;
        if (c == '"' || c == '\'')
        {
            i = closing_quote(source, i, c);
            tokens.push_back(
                {.kind = TokenKind::literal,
                 .text = source.substr(begin, i - begin),
                 .begin = begin,
                 .end = i,
                 .line = token_line});
            line += count_newlines(source, begin, i);
            continue;
        }
        if (identifier_start(c))
        {
            while (i < source.size() && identifier_part(source[i]))
            {
                ++i;
            }
            const std::string_view word{source.substr(begin, i - begin)};
            if (i < source.size() && source[i] == '"' && word.ends_with('R'))
            {
                i = raw_string_end(source, i);
                tokens.push_back(
                    {.kind = TokenKind::literal,
                     .text = source.substr(begin, i - begin),
                     .begin = begin,
                     .end = i,
                     .line = token_line});
                line += count_newlines(source, begin, i);
                continue;
            }
            if (i < source.size() && (source[i] == '"' || source[i] == '\'') &&
                (word == "u8" || word == "u" || word == "U" || word == "L"))
            {
                i = closing_quote(source, i, source[i]);
                tokens.push_back(
                    {.kind = TokenKind::literal,
                     .text = source.substr(begin, i - begin),
                     .begin = begin,
                     .end = i,
                     .line = token_line});
                line += count_newlines(source, begin, i);
                continue;
            }
            tokens.push_back(
                {.kind = TokenKind::identifier, .text = word, .begin = begin, .end = i, .line = token_line});
            continue;
        }
        if (c >= '0' && c <= '9')
        {
            ++i;
            while (i < source.size() &&
                   (identifier_part(source[i]) || source[i] == '.' || source[i] == '\'' ||
                    ((source[i] == '+' || source[i] == '-') && i > begin &&
                     (source[i - 1] == 'e' || source[i - 1] == 'E' || source[i - 1] == 'p' || source[i - 1] == 'P'))))
            {
                ++i;
            }
            tokens.push_back(
                {.kind = TokenKind::number,
                 .text = source.substr(begin, i - begin),
                 .begin = begin,
                 .end = i,
                 .line = token_line});
            continue;
        }
        i += source.substr(i, 2) == "::" ? 2 : 1;
        tokens.push_back(
            {.kind = TokenKind::punctuation,
             .text = source.substr(begin, i - begin),
             .begin = begin,
             .end = i,
             .line = token_line});
    }
    return tokens;
}

enum class MarkerKind
{
    component,
    game_script,
    actor,
    part,
    behavior,
    enumeration,
};

auto type_kind(const MarkerKind kind) -> TypeKind
{
    switch (kind)
    {
        case MarkerKind::game_script: return TypeKind::game_script;
        case MarkerKind::actor: return TypeKind::actor;
        case MarkerKind::part: return TypeKind::part;
        case MarkerKind::behavior: return TypeKind::behavior;
        default: return TypeKind::component;
    }
}

struct Marker
{
    MarkerKind kind{};
    std::string name;
    bool named{false};
    bool saved{true};
    int line{0};
};

struct Property
{
    std::string metadata;
    int line{0};
};

class Parser
{
  public:
    Parser(const std::string_view source, const std::string_view generated_include)
        : _source{source}
        , _generated_include{generated_include}
        , _tokens{tokenize(source)}
    {
    }

    auto run() -> std::expected<Header, std::vector<Diagnostic>>
    {
        std::vector<std::string> namespaces;
        parse_scope(0, _tokens.size(), namespaces, true);
        if (_errors.empty())
        {
            check_generated_include();
        }
        if (!_errors.empty())
        {
            return std::unexpected{std::move(_errors)};
        }
        return std::move(_header);
    }

  private:
    [[nodiscard]] auto text(const std::size_t i) const -> std::string_view
    {
        return i < _tokens.size() ? _tokens[i].text : std::string_view{};
    }

    [[nodiscard]] auto line(const std::size_t i) const -> int
    {
        return i < _tokens.size() ? _tokens[i].line : (_tokens.empty() ? 1 : _tokens.back().line);
    }

    auto error(const std::size_t i, std::string message) -> void
    {
        _errors.push_back({.line = line(i), .message = std::move(message)});
    }

    auto error_on_line(const int error_line, std::string message) -> void
    {
        _errors.push_back({.line = error_line, .message = std::move(message)});
    }

    [[nodiscard]] auto skip_group(const std::size_t open) const -> std::size_t
    {
        std::vector<std::string_view> closing;
        for (std::size_t i{open}; i < _tokens.size(); ++i)
        {
            const std::string_view token{text(i)};
            if (token == "(" || token == "[" || token == "{")
            {
                closing.emplace_back(token == "(" ? ")" : token == "[" ? "]" : "}");
            }
            else if (token == ")" || token == "]" || token == "}")
            {
                if (closing.empty() || closing.back() != token)
                {
                    return _tokens.size();
                }
                closing.pop_back();
                if (closing.empty())
                {
                    return i + 1;
                }
            }
        }
        return _tokens.size();
    }

    [[nodiscard]] auto skip_statement(std::size_t i, const std::size_t end) const -> std::size_t
    {
        while (i < end)
        {
            const std::string_view token{text(i)};
            if (token == "(" || token == "[" || token == "{")
            {
                i = skip_group(i);
                continue;
            }
            if (token == ";")
            {
                return i + 1;
            }
            ++i;
        }
        return end;
    }

    [[nodiscard]] auto skip_template_head(std::size_t i, const std::size_t end) const -> std::size_t
    {
        if (text(i) != "template" || text(i + 1) != "<")
        {
            return i;
        }
        int depth{0};
        for (++i; i < end; ++i)
        {
            const std::string_view token{text(i)};
            if (token == "(" || token == "[" || token == "{")
            {
                i = skip_group(i) - 1;
                continue;
            }
            depth += token == "<" ? 1 : 0;
            depth -= token == ">" ? 1 : 0;
            if (token == ">" && depth == 0)
            {
                return i + 1;
            }
        }
        return end;
    }

    [[nodiscard]] auto skip_attributes(std::size_t i, const std::size_t end) const -> std::size_t
    {
        while (i < end)
        {
            if (text(i) == "[" && text(i + 1) == "[")
            {
                i = skip_group(i);
            }
            else if (text(i) == "alignas" && text(i + 1) == "(")
            {
                i = skip_group(i + 1);
            }
            else
            {
                break;
            }
        }
        return i;
    }

    [[nodiscard]] auto unescape_string(const std::string_view token) const -> std::string
    {
        if (token.size() < 2 || token.front() != '"' || token.back() != '"')
        {
            return {};
        }
        std::string result;
        for (std::size_t i{1}; i + 1 < token.size(); ++i)
        {
            if (token[i] == '\\' && i + 2 < token.size())
            {
                ++i;
                switch (token[i])
                {
                    case 'n': result += '\n'; break;
                    case 'r': result += '\r'; break;
                    case 't': result += '\t'; break;
                    default: result += token[i]; break;
                }
            }
            else
            {
                result += token[i];
            }
        }
        return result;
    }

    auto parse_marker(const std::size_t i, Marker &marker) -> std::size_t
    {
        const std::string_view macro{text(i)};
        marker.line = line(i);
        if (macro == "PRIMAL_COMPONENT")
        {
            marker.kind = MarkerKind::component;
        }
        else if (macro == "PRIMAL_GAME_SCRIPT")
        {
            marker.kind = MarkerKind::game_script;
        }
        else if (macro == "PRIMAL_ACTOR")
        {
            marker.kind = MarkerKind::actor;
        }
        else if (macro == "PRIMAL_PART")
        {
            marker.kind = MarkerKind::part;
        }
        else if (macro == "PRIMAL_BEHAVIOR")
        {
            marker.kind = MarkerKind::behavior;
        }
        else
        {
            marker.kind = MarkerKind::enumeration;
        }
        if (text(i + 1) != "(")
        {
            error(i, std::string{macro} + " needs parentheses: " + std::string{macro} + "()");
            return i + 1;
        }

        const std::size_t after{skip_group(i + 1)};
        std::size_t option{i + 2};
        while (option + 1 < after)
        {
            if (text(option) == ",")
            {
                ++option;
                continue;
            }
            if (text(option) != "." || _tokens[option + 1].kind != TokenKind::identifier || text(option + 2) != "=" ||
                option + 3 >= after)
            {
                error(option, "invalid marker option");
                return after;
            }
            const std::string_view option_name{text(option + 1)};
            if (option_name == "name")
            {
                if (_tokens[option + 3].kind != TokenKind::literal || !text(option + 3).starts_with('"'))
                {
                    error(option, "the name must be a plain string literal");
                }
                else
                {
                    marker.name = unescape_string(text(option + 3));
                    marker.named = true;
                }
            }
            else if (option_name == "saved")
            {
                if (marker.kind != MarkerKind::component)
                {
                    error(option, ".saved is only valid on PRIMAL_COMPONENT()");
                }
                else if (text(option + 3) == "false")
                {
                    marker.saved = false;
                }
                else if (text(option + 3) != "true")
                {
                    error(option, ".saved must be true or false");
                }
            }
            else
            {
                error(option, "unknown option ." + std::string{option_name});
            }
            option += 4;
            if (text(option) == ",")
            {
                ++option;
            }
        }
        return after;
    }

    [[nodiscard]] auto is_type_marker(const std::string_view token) const -> bool
    {
        return token == "PRIMAL_COMPONENT" || token == "PRIMAL_GAME_SCRIPT" || token == "PRIMAL_ACTOR" ||
               token == "PRIMAL_PART" || token == "PRIMAL_BEHAVIOR";
    }

    [[nodiscard]] auto find_body(std::size_t i, const std::size_t end) const -> std::size_t
    {
        int angles{0};
        while (i < end)
        {
            const std::string_view token{text(i)};
            if (token == "(" || token == "[")
            {
                i = skip_group(i);
                continue;
            }
            if (token == "<")
            {
                ++angles;
            }
            else if (token == ">" && angles > 0)
            {
                --angles;
            }
            else if (token == "{" && angles == 0)
            {
                return i;
            }
            else if (token == ";" && angles == 0)
            {
                return end;
            }
            ++i;
        }
        return end;
    }

    // The first base class between a class's name and its body: without access and `virtual`, and with a space only
    // between two words. Empty when there is none.
    [[nodiscard]] auto first_base(std::size_t i, const std::size_t open) const -> std::string
    {
        while (i < open && text(i) != ":")
        {
            ++i;
        }
        std::string result;
        int depth{0};
        bool last_was_word{false};
        for (++i; i < open; ++i)
        {
            const std::string_view token{text(i)};
            if (token == "public" || token == "protected" || token == "private" || token == "virtual")
            {
                continue;
            }
            if (token == "," && depth == 0)
            {
                break;
            }
            if (token == "(")
            {
                const std::size_t after{skip_group(i)};
                result += _source.substr(_tokens[i].begin, _tokens[after - 1].end - _tokens[i].begin);
                i = after - 1;
                last_was_word = false;
                continue;
            }
            depth += token == "<" ? 1 : 0;
            depth -= token == ">" ? 1 : 0;
            const bool is_word{_tokens[i].kind == TokenKind::identifier || _tokens[i].kind == TokenKind::number};
            if (is_word && last_was_word)
            {
                result += ' ';
            }
            result += token;
            last_was_word = is_word;
        }
        return result;
    }

    auto parse_scope(
        std::size_t i,
        const std::size_t end,
        std::vector<std::string> &namespaces,
        const bool namespace_scope) -> void
    {
        std::optional<Marker> pending;
        while (i < end)
        {
            if (_tokens[i].kind == TokenKind::directive)
            {
                ++i;
                continue;
            }
            const std::string_view token{text(i)};
            if (pending)
            {
                if (token == "template")
                {
                    error(
                        i,
                        std::string{pending->kind == MarkerKind::enumeration ? "PRIMAL_ENUM" : "reflection marker"} +
                            " can't be applied to a template");
                    pending.reset();
                    i = skip_template_head(i, end);
                    i = skip_statement(i, end);
                    continue;
                }
                if (token == "class" || token == "struct" || token == "enum")
                {
                    i = parse_type(i, end, namespaces, namespace_scope, pending);
                    pending.reset();
                    if (text(i) == ";")
                    {
                        ++i;
                    }
                    continue;
                }
                error(
                    i,
                    std::string{pending->kind == MarkerKind::enumeration ? "PRIMAL_ENUM()" : "reflection marker"} +
                        " must be followed by a class or struct definition");
                pending.reset();
            }

            if (token == "PRIMAL_PROPERTY")
            {
                error(
                    i,
                    "PRIMAL_PROPERTY() is outside a class marked with PRIMAL_COMPONENT(), PRIMAL_GAME_SCRIPT(), "
                    "PRIMAL_ACTOR(), PRIMAL_PART() or PRIMAL_BEHAVIOR()");
                i = text(i + 1) == "(" ? skip_group(i + 1) : i + 1;
                continue;
            }
            if (token == "PRIMAL_ENUM" || is_type_marker(token))
            {
                Marker marker{};
                i = parse_marker(i, marker);
                if (marker.kind == MarkerKind::enumeration && !namespace_scope)
                {
                    error_on_line(marker.line, "PRIMAL_ENUM() must be at namespace scope");
                    continue;
                }
                pending = std::move(marker);
                continue;
            }
            if (token == "namespace")
            {
                i = parse_namespace(i, end, namespaces);
                continue;
            }
            if (token == "class" || token == "struct")
            {
                i = parse_type(i, end, namespaces, namespace_scope, std::nullopt);
                if (text(i) == ";")
                {
                    ++i;
                }
                continue;
            }
            if (token == "enum")
            {
                i = skip_statement(i, end);
                continue;
            }
            if (token == "template")
            {
                i = skip_template_head(i, end);
                if (text(i) == "class" || text(i) == "struct")
                {
                    i = parse_type(i, end, namespaces, namespace_scope, std::nullopt);
                    if (text(i) == ";")
                    {
                        ++i;
                    }
                }
                else
                {
                    i = skip_statement(i, end);
                }
                continue;
            }
            i = skip_statement(i, end);
        }
        if (pending)
        {
            _errors.push_back(
                {.line = pending->line, .message = "reflection marker at the end of a scope has no type after it"});
        }
    }

    auto parse_namespace(std::size_t i, const std::size_t end, std::vector<std::string> &namespaces) -> std::size_t
    {
        ++i;
        std::vector<std::string> names;
        while (i < end && text(i) != "{")
        {
            if (_tokens[i].kind == TokenKind::identifier && text(i) != "inline")
            {
                names.emplace_back(text(i));
            }
            else if (text(i) == "=" || text(i) == ";")
            {
                return skip_statement(i, end);
            }
            ++i;
        }
        if (i >= end)
        {
            return end;
        }
        const std::size_t after{skip_group(i)};
        const std::size_t original_size{namespaces.size()};
        if (names.empty())
        {
            namespaces.emplace_back();
        }
        namespaces.insert(namespaces.end(), names.begin(), names.end());
        parse_scope(i + 1, after - 1, namespaces, true);
        namespaces.resize(original_size);
        return after;
    }

    auto parse_type(
        std::size_t i,
        const std::size_t end,
        std::vector<std::string> &namespaces,
        const bool namespace_scope,
        const std::optional<Marker> &marker) -> std::size_t
    {
        const bool is_enum{text(i) == "enum"};
        std::size_t name_index{i + 1};
        if (is_enum)
        {
            if (text(name_index) != "class" && text(name_index) != "struct")
            {
                if (marker)
                {
                    error(i, "PRIMAL_ENUM() must be followed by an enum class");
                }
                return skip_statement(i, end);
            }
            ++name_index;
        }
        name_index = skip_attributes(name_index, end);
        if (name_index >= end || _tokens[name_index].kind != TokenKind::identifier)
        {
            if (marker)
            {
                error(i, "reflection marker must be followed by a named type definition");
            }
            return skip_statement(i, end);
        }
        const std::string name{text(name_index)};
        const std::size_t open{find_body(name_index + 1, end)};
        if (open == end)
        {
            if (marker)
            {
                error_on_line(
                    marker->line,
                    std::string{is_enum ? "PRIMAL_ENUM()" : "reflection marker"} + " must be followed by a definition");
            }
            return skip_statement(name_index + 1, end);
        }
        const std::size_t after{skip_group(open)};
        const std::size_t close{after > 0 ? after - 1 : end};
        if (is_enum)
        {
            if (marker && marker->kind != MarkerKind::enumeration)
            {
                error(i, "this marker must precede a class or struct: PRIMAL_ENUM() is the one for an enum");
            }
            else if (marker)
            {
                if (!namespace_scope)
                {
                    error_on_line(marker->line, "PRIMAL_ENUM() must be at namespace scope");
                }
                else if (std::ranges::any_of(namespaces, [](const std::string &part) { return part.empty(); }))
                {
                    error_on_line(marker->line, "PRIMAL_ENUM() can't be used in an anonymous namespace");
                }
                else
                {
                    parse_enum(i, name_index, open, close, namespaces, *marker);
                }
            }
            return after;
        }
        if (marker && marker->kind == MarkerKind::enumeration)
        {
            error(i, "PRIMAL_ENUM() must be followed by an enum class");
            return after;
        }
        std::optional<Type> type;
        if (marker)
        {
            type = Type{
                .kind = type_kind(marker->kind),
                .name = name,
                .registered_name = marker->named ? marker->name : name,
                .saved = marker->saved,
                .line = marker->line};
            if (is_actor_class(type->kind))
            {
                type->base = first_base(name_index + 1, open);
                if (type->base.empty())
                {
                    error(
                        i,
                        "marked class " + name +
                            " needs its base class: actor::Actor, actor::Part, actor::Behavior or one derived from "
                            "them");
                }
            }
        }
        parse_class_body(open + 1, close, namespaces, type ? &*type : nullptr);
        if (type)
        {
            if (type->body_line == 0)
            {
                error_on_line(type->line, "marked type " + name + " has no PRIMAL_GENERATED_BODY()");
            }
            _header.types.push_back(std::move(*type));
        }
        return after;
    }

    auto parse_enum(
        const std::size_t declaration,
        const std::size_t name_index,
        const std::size_t open,
        const std::size_t close,
        const std::vector<std::string> &namespaces,
        const Marker &marker) -> void
    {
        Enum info{
            .name = std::string{text(name_index)},
            .registered_name = marker.named ? marker.name : std::string{text(name_index)},
            .namespaces = namespaces,
            .line = marker.line};
        for (std::size_t i{name_index + 1}; i < open; ++i)
        {
            if (text(i) == ":" && i + 1 < open)
            {
                info.underlying_type =
                    std::string{_source.substr(_tokens[i + 1].begin, _tokens[open - 1].end - _tokens[i + 1].begin)};
                break;
            }
        }
        bool expecting_enumerator{true};
        for (std::size_t i{open + 1}; i < close; ++i)
        {
            if (text(i) == "(" || text(i) == "[" || text(i) == "{")
            {
                i = skip_group(i) - 1;
            }
            else if (text(i) == ",")
            {
                expecting_enumerator = true;
            }
            else if (expecting_enumerator && _tokens[i].kind == TokenKind::identifier)
            {
                info.enumerators.emplace_back(text(i));
                expecting_enumerator = false;
            }
            else
            {
                expecting_enumerator = false;
            }
        }
        static_cast<void>(declaration);
        _header.enums.push_back(std::move(info));
    }

    auto parse_class_body(std::size_t i, const std::size_t end, std::vector<std::string> &namespaces, Type *const type)
        -> void
    {
        std::optional<Property> property;
        std::optional<Marker> pending;
        while (i < end)
        {
            if (_tokens[i].kind == TokenKind::directive)
            {
                ++i;
                continue;
            }
            const std::string_view token{text(i)};
            if ((token == "public" || token == "private" || token == "protected") && text(i + 1) == ":")
            {
                i += 2;
                continue;
            }
            if (token == "PRIMAL_GENERATED_BODY")
            {
                if (type != nullptr)
                {
                    if (type->body_line != 0)
                    {
                        error(i, "a marked type has more than one PRIMAL_GENERATED_BODY()");
                    }
                    type->body_line = line(i);
                    if (text(i + 1) != "(" || text(i + 2) != ")")
                    {
                        error(i, "PRIMAL_GENERATED_BODY() takes no arguments");
                    }
                }
                i = text(i + 1) == "(" ? skip_group(i + 1) : i + 1;
                continue;
            }
            if (token == "PRIMAL_PROPERTY")
            {
                if (type == nullptr)
                {
                    error(
                        i,
                        "PRIMAL_PROPERTY() is outside a class marked with PRIMAL_COMPONENT() or PRIMAL_GAME_SCRIPT()");
                }
                if (property)
                {
                    error(i, "two PRIMAL_PROPERTY() markers appear before a data member");
                }
                const int property_line{line(i)};
                if (text(i + 1) != "(")
                {
                    error(i, "PRIMAL_PROPERTY needs parentheses: PRIMAL_PROPERTY()");
                    ++i;
                    continue;
                }
                const std::size_t after{skip_group(i + 1)};
                std::string metadata;
                const std::size_t first{_tokens[i + 1].end};
                const std::size_t last{_tokens[after - 1].begin};
                if (first < last)
                {
                    metadata = std::string{_source.substr(first, last - first)};
                }
                property = Property{.metadata = std::move(metadata), .line = property_line};
                i = after;
                continue;
            }
            if (token == "PRIMAL_ENUM")
            {
                error(i, "PRIMAL_ENUM() must be at namespace scope");
                Marker marker{};
                i = parse_marker(i, marker);
                continue;
            }
            if (is_type_marker(token))
            {
                if (pending)
                {
                    error(i, "a reflection marker must be followed by a class or struct definition");
                }
                Marker marker{};
                i = parse_marker(i, marker);
                pending = std::move(marker);
                continue;
            }
            if (pending)
            {
                if (token == "class" || token == "struct" || token == "enum")
                {
                    i = parse_type(i, end, namespaces, false, pending);
                    pending.reset();
                    if (text(i) == ";")
                    {
                        ++i;
                    }
                    continue;
                }
                error(i, "a reflection marker must be followed by a class or struct definition");
                pending.reset();
            }
            if (token == "class" || token == "struct" || token == "enum")
            {
                if (property)
                {
                    error_on_line(property->line, "PRIMAL_PROPERTY() must be followed by a data member");
                    property.reset();
                }
                i = parse_type(i, end, namespaces, false, std::nullopt);
                if (text(i) == ";")
                {
                    ++i;
                }
                continue;
            }
            if (token == "template")
            {
                if (property)
                {
                    error_on_line(property->line, "PRIMAL_PROPERTY() must be followed by a data member");
                    property.reset();
                }
                i = skip_template_head(i, end);
                i = skip_statement(i, end);
                continue;
            }
            if (token == "using" || token == "typedef" || token == "friend" || token == "static_assert")
            {
                if (property)
                {
                    error_on_line(property->line, "PRIMAL_PROPERTY() must be followed by a data member");
                    property.reset();
                }
                i = skip_statement(i, end);
                continue;
            }
            i = parse_member(i, end, type, property);
            property.reset();
        }
        if (property)
        {
            error_on_line(property->line, "PRIMAL_PROPERTY() at the end of a class has no data member after it");
        }
        if (pending)
        {
            error_on_line(pending->line, "reflection marker at the end of a class has no type after it");
        }
    }

    [[nodiscard]] auto declaration_keyword(const std::string_view token) const -> bool
    {
        constexpr std::string_view keywords[]{"alignas",  "auto",         "bool",    "char",     "class",
                                              "const",    "constexpr",    "double",  "enum",     "extern",
                                              "float",    "friend",       "inline",  "int",      "long",
                                              "mutable",  "register",     "short",   "signed",   "static",
                                              "struct",   "thread_local", "typedef", "typename", "union",
                                              "unsigned", "using",        "virtual", "void",     "volatile"};
        return std::ranges::find(keywords, token) != std::ranges::end(keywords);
    }

    // Whether the token before `i` ends a member's or a base class's name, as in `Base<T>{...}`.
    [[nodiscard]] auto follows_type_or_name(const std::size_t i) const -> bool
    {
        return i > 0 && (_tokens[i - 1].kind == TokenKind::identifier || text(i - 1) == ">");
    }

    auto parse_member(
        const std::size_t start,
        const std::size_t end,
        Type *const type,
        const std::optional<Property> &property) -> std::size_t
    {
        std::size_t i{skip_attributes(start, end)};
        bool is_static{false};
        bool is_function{false};
        bool in_initializer{false};
        bool constructor_initializers{false};
        bool expecting_initializer{false};
        std::optional<std::size_t> name;
        std::optional<std::size_t> problem;
        std::string problem_text;
        int angles{0};
        for (; i < end; ++i)
        {
            const std::string_view token{text(i)};
            if (token == "static" && !in_initializer)
            {
                is_static = true;
            }
            if (token == "<" && !in_initializer)
            {
                ++angles;
                continue;
            }
            if (token == ">" && !in_initializer && angles > 0)
            {
                --angles;
                continue;
            }
            if (angles > 0)
            {
                if (token == "(" || token == "[" || token == "{")
                {
                    i = skip_group(i) - 1;
                }
                continue;
            }
            if (token == "(" || token == "[")
            {
                if (token == "[" && text(i + 1) == "[")
                {
                    i = skip_group(i) - 1;
                    continue;
                }
                if (constructor_initializers && expecting_initializer && follows_type_or_name(i))
                {
                    i = skip_group(i) - 1;
                    expecting_initializer = false;
                    continue;
                }
                if (token == "[" && !in_initializer && !is_function)
                {
                    if (!problem)
                    {
                        problem = i;
                        problem_text = "a C array can't be reflected; use std::array<T, N>";
                    }
                }
                else if (token == "(" && !in_initializer)
                {
                    is_function = true;
                }
                i = skip_group(i) - 1;
                continue;
            }
            if (token == "=" && !is_function)
            {
                in_initializer = true;
                continue;
            }
            if (token == ":" && is_function && !in_initializer)
            {
                constructor_initializers = true;
                expecting_initializer = true;
                continue;
            }
            if (token == ":" && !is_function && !in_initializer)
            {
                if (!problem)
                {
                    problem = i;
                    problem_text = "a bit-field can't be reflected";
                }
                continue;
            }
            if (token == "," && constructor_initializers)
            {
                expecting_initializer = true;
                continue;
            }
            if (token == "," && !is_function)
            {
                if (!problem)
                {
                    problem = i;
                    problem_text = "declare one declarator per reflected member";
                }
                continue;
            }
            if (token == "{")
            {
                if (is_function)
                {
                    if (constructor_initializers && expecting_initializer && follows_type_or_name(i))
                    {
                        i = skip_group(i) - 1;
                        expecting_initializer = false;
                        continue;
                    }
                    const std::size_t after_body{skip_group(i)};
                    return text(after_body) == ";" ? after_body + 1 : after_body;
                }
                in_initializer = true;
                i = skip_group(i) - 1;
                continue;
            }
            if (token == ";")
            {
                const bool data_member{!is_function && name.has_value()};
                if (property && !data_member)
                {
                    error_on_line(property->line, "PRIMAL_PROPERTY() must be followed by a data member");
                }
                if (data_member && type != nullptr && (type->kind == TypeKind::component || property.has_value()))
                {
                    if (is_static)
                    {
                        if (property)
                        {
                            error_on_line(property->line, "a static member can't be a reflected field");
                        }
                    }
                    else if (problem)
                    {
                        error(*problem, problem_text);
                    }
                    else
                    {
                        type->fields.push_back(
                            {.name = std::string{text(*name)},
                             .metadata = property ? property->metadata : std::string{},
                             .line = line(*name)});
                    }
                }
                return i + 1;
            }
            if (_tokens[i].kind == TokenKind::identifier && !is_function && !in_initializer &&
                !declaration_keyword(token))
            {
                name = i;
            }
        }
        if (property)
        {
            error_on_line(property->line, "PRIMAL_PROPERTY() must be followed by a data member");
        }
        return end;
    }

    auto check_generated_include() -> void
    {
        std::optional<std::size_t> generated;
        std::optional<std::size_t> last_include;
        for (std::size_t i{0}; i < _tokens.size(); ++i)
        {
            if (_tokens[i].kind != TokenKind::directive)
            {
                continue;
            }
            std::string_view directive{text(i)};
            directive.remove_prefix(1);
            while (!directive.empty() && (directive.front() == ' ' || directive.front() == '\t'))
            {
                directive.remove_prefix(1);
            }
            if (!directive.starts_with("include"))
            {
                continue;
            }
            last_include = i;
            const std::size_t first_quote{directive.find('"')};
            const std::size_t last_quote{
                first_quote == std::string_view::npos ? first_quote : directive.find('"', first_quote + 1)};
            if (last_quote != std::string_view::npos)
            {
                const std::string_view path{directive.substr(first_quote + 1, last_quote - first_quote - 1)};
                if (path == _generated_include || path.ends_with("/" + std::string{_generated_include}))
                {
                    generated = i;
                }
            }
        }
        _header.includes_generated = generated.has_value();
        if (_header.types.empty() && _header.enums.empty())
        {
            return;
        }
        if (!generated)
        {
            const int marker_line{!_header.types.empty() ? _header.types.front().line : _header.enums.front().line};
            error_on_line(
                marker_line, "a header with reflected types must #include \"" + std::string{_generated_include} + "\"");
        }
        else if (last_include && *last_include != *generated)
        {
            error(*last_include, "the generated header must be the last #include");
        }
    }

    std::string_view _source;
    std::string_view _generated_include;
    std::vector<Token> _tokens;
    Header _header;
    std::vector<Diagnostic> _errors;
};

}

auto parse_header(const std::string_view source, const std::string_view generated_include)
    -> std::expected<Header, std::vector<Diagnostic>>
{
    return Parser{source, generated_include}.run();
}

}
