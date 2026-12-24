// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "ReflectParser.h"
#include "ReflectWriter.h"

#include <doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

TEST_SUITE_BEGIN("reflection tool");

namespace
{

using namespace primal::reflect_tool;

auto update_goldens_enabled() -> bool
{
#if defined(_MSC_VER)
    char *value{nullptr};
    std::size_t size{0};
    const auto result{_dupenv_s(&value, &size, "PRIMAL_UPDATE_GOLDEN")};
    const bool enabled{result == 0 && value != nullptr};
    std::free(value);
    return enabled;
#else
    return std::getenv("PRIMAL_UPDATE_GOLDEN") != nullptr;
#endif
}

auto fixture_path(const std::string_view name, const std::string_view extension = ".h") -> std::filesystem::path
{
    return std::filesystem::path{PRIMAL_TEST_DATA_DIR} / "Reflection" / (std::string{name} + std::string{extension});
}

auto read_file(const std::filesystem::path &path) -> std::string
{
    std::ifstream file{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

auto parse_golden(const std::string_view name, const std::string_view source) -> void
{
    const std::string generated_name{std::string{name} + ".generated.h"};
    const auto parsed{parse_header(source, generated_name)};
    REQUIRE(parsed.has_value());
    const std::string actual{
        write_generated(*parsed, std::string{name} + ".h", file_id("Reflection/" + std::string{name} + ".h"))};
    const std::filesystem::path expected_path{fixture_path(name, ".generated.h")};
    if (update_goldens_enabled())
    {
        std::ofstream expected{expected_path, std::ios::binary};
        expected << actual;
        REQUIRE(expected.good());
        MESSAGE("Updated golden file: " << expected_path.string());
    }
    CHECK(actual == read_file(expected_path));
}

auto parse_fixture(const std::string_view name) -> void
{
    const std::string source{read_file(fixture_path(name))};
    REQUIRE_FALSE(source.empty());
    parse_golden(name, source);
}

auto first_error(const std::string_view source, const std::string_view generated_include, const std::string_view text)
    -> int
{
    const auto parsed{parse_header(source, generated_include)};
    REQUIRE_FALSE(parsed.has_value());
    REQUIRE_FALSE(parsed.error().empty());
    CHECK(parsed.error().front().message.find(text) != std::string::npos);
    return parsed.error().front().line;
}

}

TEST_CASE("component_basic golden")
{
    parse_fixture("component_basic");
}

TEST_CASE("component_saved_false_named golden")
{
    parse_fixture("component_saved_false_named");
}

TEST_CASE("game_script_properties golden")
{
    parse_fixture("game_script_properties");
}

TEST_CASE("enum_in_nested_namespace golden")
{
    parse_fixture("enum_in_nested_namespace");
}

TEST_CASE("nested_templates golden")
{
    parse_fixture("nested_templates");
}

TEST_CASE("property_with_parens_and_commas golden")
{
    parse_fixture("property_with_parens_and_commas");
}

TEST_CASE("actor_classes golden")
{
    parse_fixture("actor_classes");
}

TEST_CASE("crlf_bom golden")
{
    const std::string source{"\xef\xbb\xbf#pragma once\r\n"
                             "#include \"EngineAPI/Reflection.h\"\r\n"
                             "#include \"crlf_bom.generated.h\"\r\n"
                             "PRIMAL_COMPONENT()\r\n"
                             "struct CrLfBom\r\n"
                             "{\r\n"
                             "    PRIMAL_GENERATED_BODY()\r\n"
                             "    f32 value{};\r\n"
                             "};\r\n"};
    parse_golden("crlf_bom", source);
}

TEST_CASE("unmarked code, nested classes, and marker-like string contents are skipped")
{
    const auto parsed{parse_header(
        "#include \"Nested.generated.h\"\n"
        "template <typename T, int N = (3 > 2)> struct Box { T values[N]; };\n"
        "struct Outer { PRIMAL_COMPONENT() struct Inner { PRIMAL_GENERATED_BODY() f32 value; }; };\n"
        "const char *text{R\"tag(PRIMAL_COMPONENT() PRIMAL_PROPERTY())tag\"};\n",
        "Nested.generated.h")};
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->types.size() == 1);
    CHECK(parsed->types[0].name == "Inner");
    REQUIRE(parsed->types[0].fields.size() == 1);
    CHECK(parsed->types[0].fields[0].name == "value");
}

TEST_CASE("an actor class keeps its first base class")
{
    const auto base_of = [](const std::string &bases) -> std::string
    {
        const auto parsed{parse_header(
            "#include \"A.generated.h\"\nPRIMAL_ACTOR()\nclass A final " + bases + " { PRIMAL_GENERATED_BODY() };\n",
            "A.generated.h")};
        REQUIRE(parsed.has_value());
        REQUIRE(parsed->types.size() == 1);
        return parsed->types[0].base;
    };
    CHECK(base_of(": public primal::actor::Actor, private Helper") == "primal::actor::Actor");
    CHECK(base_of(": virtual protected Base<A, B<C>>, Other") == "Base<A,B<C>>");
    CHECK(base_of(": Base<std::array<unsigned int, 2>>") == "Base<std::array<unsigned int,2>>");
    CHECK(base_of(": public Base<(1 > 0), int>") == "Base<(1 > 0),int>");
}

TEST_CASE("a field after a constructor with several initializers is kept")
{
    const auto parsed{parse_header(
        "#include \"A.generated.h\"\n"
        "PRIMAL_COMPONENT()\nstruct A\n{\n    PRIMAL_GENERATED_BODY()\n"
        "    explicit A(int x) : Base<int>{x}, a{x}, b(x), c{f<int>(\"c\")} {}\n    f32 speed{2.f};\n"
        "    A() : Base<int>(1), a{1} { a = 2; }\n    f32 range;\n};\n",
        "A.generated.h")};
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->types.size() == 1);
    REQUIRE(parsed->types[0].fields.size() == 2);
    CHECK(parsed->types[0].fields[0].name == "speed");
    CHECK(parsed->types[0].fields[1].name == "range");
}

TEST_CASE("the generated include is required and must be last")
{
    constexpr std::string_view type{"PRIMAL_COMPONENT()\nstruct A { PRIMAL_GENERATED_BODY() f32 x; };\n"};
    CHECK(first_error(type, "A.generated.h", "must #include \"A.generated.h\"") == 1);
    CHECK(
        first_error(
            "#include \"A.generated.h\"\n#include <vector>\n" + std::string{type},
            "A.generated.h",
            "must be the last #include") == 2);
    CHECK(parse_header("#include \"dir/A.generated.h\"\n" + std::string{type}, "A.generated.h").has_value());
}

TEST_CASE("invalid reflected declarations report their source line")
{
    CHECK(
        first_error(
            "#include \"A.generated.h\"\nPRIMAL_COMPONENT()\nstruct A {\n PRIMAL_GENERATED_BODY()\n f32 x[3];\n};\n",
            "A.generated.h",
            "use std::array") == 5);
    CHECK(
        first_error(
            "#include \"A.generated.h\"\nPRIMAL_COMPONENT()\nstruct A {\n PRIMAL_GENERATED_BODY()\n u32 x : 3;\n};\n",
            "A.generated.h",
            "bit-field") == 5);
    CHECK(
        first_error(
            "#include \"A.generated.h\"\nPRIMAL_COMPONENT()\nstruct A {\n PRIMAL_GENERATED_BODY()\n f32 x, y;\n};\n",
            "A.generated.h",
            "one declarator") == 5);
    CHECK(
        first_error(
            "#include \"A.generated.h\"\nconst char *text = R\"tag(\nPRIMAL_COMPONENT()\n)tag\";\n"
            "PRIMAL_COMPONENT()\nstruct A {\n PRIMAL_GENERATED_BODY()\n f32 values[3];\n};\n",
            "A.generated.h",
            "use std::array") == 8);
    CHECK(first_error("PRIMAL_ACTOR()\nclass A {} ;\n", "A.generated.h", "needs its base class") == 2);
    CHECK(first_error("PRIMAL_PART()\nclass P {} ;\n", "P.generated.h", "needs its base class") == 2);
    CHECK(first_error("PRIMAL_BEHAVIOR()\nclass B {} ;\n", "B.generated.h", "needs its base class") == 2);
    CHECK(first_error("PRIMAL_ACTOR()\nclass A : public Actor {};\n", "A.generated.h", "PRIMAL_GENERATED_BODY()") == 1);
    CHECK(
        first_error("PRIMAL_ACTOR(.saved = false)\nclass A : public Actor {};\n", "A.generated.h", ".saved is only") ==
        1);
    CHECK(first_error("PRIMAL_ACTOR()\nenum class E { a };\n", "E.generated.h", "PRIMAL_ENUM()") == 2);
    CHECK(first_error("PRIMAL_COMPONENT()\nstruct A {};\n", "A.generated.h", "PRIMAL_GENERATED_BODY()") == 1);
    CHECK(first_error("PRIMAL_COMPONENT()\nauto f() -> void;\n", "A.generated.h", "must be followed") == 2);
    CHECK(first_error("PRIMAL_PROPERTY()\nf32 outside;\n", "A.generated.h", "outside a class") == 1);
}

TEST_CASE("a header without markers needs no generated include")
{
    const auto parsed{parse_header("struct Plain { int x; };\n", "Plain.generated.h")};
    REQUIRE(parsed.has_value());
    CHECK(parsed->types.empty());
    CHECK(parsed->enums.empty());
    CHECK_FALSE(parsed->needs_generated());
}

TEST_CASE("file ids are stable and distinguish paths")
{
    const std::string id{file_id("Reflection/component_basic.h")};
    CHECK(id.starts_with("component_basic_h_"));
    CHECK(id == file_id("Reflection/component_basic.h"));
    CHECK(id != file_id("Other/component_basic.h"));
}

TEST_SUITE_END();
