// Copyright (c) 2026 Charles Smith
// Distributed under the MIT license. See the LICENSE file in the project root for more information.
#include "Core/Log.h"
#include "Platform/Platform.h"
#include "ShaderManifest.h"

#include <doctest.h>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

using namespace primal;

namespace
{

class LogCapture
{
  public:
    LogCapture()
        : _sink_id{log::add_sink(&LogCapture::receive, this)}
        , _level{log::level()}
    {
        log::enable_console(false);
    }

    ~LogCapture()
    {
        log::remove_sink(_sink_id);
        log::set_level(_level);
        log::enable_console(true);
    }

    LogCapture(const LogCapture &) = delete;
    auto operator=(const LogCapture &) -> LogCapture & = delete;
    LogCapture(LogCapture &&) = delete;
    auto operator=(LogCapture &&) -> LogCapture & = delete;

    mutable std::vector<std::string> messages;

  private:
    static auto receive(const log::Message &message, void *user_data) -> void
    {
        auto *const self{static_cast<LogCapture *>(user_data)};
        self->messages.emplace_back(message.text);
    }

    u32 _sink_id;
    log::Level _level;
};

[[nodiscard]] auto invalid_manifest(const std::string_view text) -> bool
{
    return !parse_shader_manifest(text, "manifest.shaders");
}

}

TEST_SUITE("shader manifest")
{

    TEST_CASE("the test shader manifest has three groups")
    {
        REQUIRE(platform::set_current_directory_to_executable_path());
        const auto parsed{read_shader_manifest("../../EngineTest/TestShader.shaders")};
        REQUIRE(parsed);
        REQUIRE(parsed->size() == 3);

        CHECK((*parsed)[0].name == "TestShaderVS");
        CHECK((*parsed)[0].type == graphics::ShaderType::vertex);
        REQUIRE((*parsed)[0].variants.size() == 3);
        CHECK((*parsed)[0].variants[0].key == 0);
        CHECK((*parsed)[0].variants[0].defines == std::vector<std::string>{"ELEMENTS_TYPE=0"});
        CHECK((*parsed)[0].variants[1].key == 1);
        CHECK((*parsed)[0].variants[1].defines == std::vector<std::string>{"ELEMENTS_TYPE=1"});
        CHECK((*parsed)[0].variants[2].key == 3);
        CHECK((*parsed)[0].variants[2].defines == std::vector<std::string>{"ELEMENTS_TYPE=3"});
        CHECK((*parsed)[0].file.filename() == "TestShader.hlsl");

        CHECK((*parsed)[1].name == "TestShaderPS");
        CHECK((*parsed)[1].type == graphics::ShaderType::pixel);
        REQUIRE((*parsed)[1].variants.size() == 1);
        CHECK((*parsed)[1].variants[0].key == u32_invalid_id);
        CHECK((*parsed)[1].variants[0].defines.empty());
        CHECK((*parsed)[1].file.filename() == "TestShader.hlsl");

        CHECK((*parsed)[2].name == "TestShaderPSTextured");
        CHECK((*parsed)[2].type == graphics::ShaderType::pixel);
        REQUIRE((*parsed)[2].variants.size() == 1);
        CHECK((*parsed)[2].variants[0].key == u32_invalid_id);
        CHECK((*parsed)[2].variants[0].defines == std::vector<std::string>{"TEXTURED_MTL=1"});
        CHECK((*parsed)[2].file.filename() == "TestShader.hlsl");
    }

    TEST_CASE("each manifest validation rule rejects invalid text")
    {
        const LogCapture capture{};
        CHECK(invalid_manifest("unknown thing\n"));
        CHECK(invalid_manifest("group only\n"));
        CHECK(invalid_manifest("group x invalid x.hlsl Main\n    variant none\n"));
        CHECK(invalid_manifest("variant none\n"));
        CHECK(invalid_manifest("group x vertex x.hlsl Main\n    variant nope\n"));
        CHECK(invalid_manifest("group x vertex x.hlsl Main\n    variant 4294967295\n"));
        CHECK(invalid_manifest("group x vertex x.hlsl Main\n    variant 1\n    variant 1\n"));
        CHECK(invalid_manifest(
            "group x vertex x.hlsl Main\n    variant 1\ngroup x pixel x.hlsl Main\n    variant none\n"));
        CHECK(invalid_manifest("group x pixel x.hlsl Main\n"));
        CHECK(invalid_manifest("group x vertex x.hlsl Main\n    variant none\n"));
        CHECK(invalid_manifest("group x pixel x.hlsl Main\n    variant 1\n"));
        CHECK(invalid_manifest("group x pixel x.hlsl Main\n    variant none\n    variant none\n"));
        CHECK(invalid_manifest("group x pixel x.hlsl Main\n    variant none FOO\n"));
    }

    TEST_CASE("comments and blank lines are ignored")
    {
        const auto parsed{parse_shader_manifest(
            "# before\n\n group x compute x.hlsl Main # after\n\tvariant none FOO=1 # define\n",
            "folder/test.shaders")};
        REQUIRE(parsed);
        REQUIRE(parsed->size() == 1);
        CHECK((*parsed)[0].variants[0].defines == std::vector<std::string>{"FOO=1"});
        CHECK((*parsed)[0].file == std::filesystem::path{"folder/x.hlsl"});
    }

    TEST_CASE("several manifest errors are all reported")
    {
        LogCapture capture{};
        const auto parsed{parse_shader_manifest("bad\nalso bad\n", "manifest.shaders")};
        CHECK_FALSE(parsed);
        REQUIRE(capture.messages.size() == 2);
        CHECK(capture.messages[0].starts_with("manifest.shaders(1): error: "));
        CHECK(capture.messages[1].starts_with("manifest.shaders(2): error: "));
    }
}
