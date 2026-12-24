# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# EditorUI: the editor's UI layer, the only editor code that includes imgui.h. A static library with Dear ImGui's sources
# (downloaded at configure time, cmake/PrimalDependencies.cmake) and the editor's ImGui backend. On Windows:
# EditorUI.vcxproj. EditorUITest is the same with Dear ImGui Test Engine, for the unit tests (EditorUITest.vcxproj).

set(PRIMAL_EDITOR_UI_SOURCES
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_demo.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
    "${imgui_SOURCE_DIR}/misc/freetype/imgui_freetype.cpp"
    "${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp"
    Canvas.cpp
    Gizmo.cpp
    ImGuiBackend.cpp
    Layout.cpp
    PngFile.cpp
    Theme.cpp
    Widgets.cpp
)
set(PRIMAL_IMGUI_TEST_ENGINE_SOURCES
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_capture_tool.cpp"
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_context.cpp"
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_coroutine.cpp"
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_engine.cpp"
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_exporters.cpp"
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_perftool.cpp"
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_ui.cpp"
    "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_utils.cpp"
)

# What the code that includes the UI layer's headers needs, from either library.
add_library(EditorUIHeaders INTERFACE)
# ImGui's folder is a system include: its headers' warnings don't fail -Werror in the code that includes them.
target_include_directories(EditorUIHeaders SYSTEM INTERFACE "${imgui_SOURCE_DIR}")
target_include_directories(EditorUIHeaders INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}")
# IconsLucide.h: the ICON_LC_* strings, for every file that draws an icon.
target_include_directories(EditorUIHeaders SYSTEM INTERFACE "${icons_lucide_SOURCE_DIR}")
# ImGuiConfig.h is ImGui's user configuration, for ImGui's sources and every file that includes imgui.h.
target_compile_definitions(EditorUIHeaders INTERFACE IMGUI_USER_CONFIG="ImGuiConfig.h")
target_link_libraries(EditorUIHeaders INTERFACE Engine)
# FreeType renders the fonts (ImGuiConfig.h's IMGUI_ENABLE_FREETYPE); imgui_freetype.cpp in both libraries needs it.
target_link_libraries(EditorUIHeaders INTERFACE Freetype::Freetype)

# stb_image.h decodes the pictures the UI shows.
target_include_directories(EditorUIHeaders SYSTEM INTERFACE "${stb_image_SOURCE_DIR}")

add_library(EditorUI STATIC ${PRIMAL_EDITOR_UI_SOURCES})
target_link_libraries(EditorUI PUBLIC EditorUIHeaders)

# EditorUITest: the same UI layer with Dear ImGui's test engine hooks and the test engine itself, for the unit tests
# only. The test engine's license isn't MIT: no program the project ships links this library.
add_library(EditorUITest STATIC ${PRIMAL_EDITOR_UI_SOURCES} ${PRIMAL_IMGUI_TEST_ENGINE_SOURCES})
target_link_libraries(EditorUITest PUBLIC EditorUIHeaders)
target_include_directories(EditorUITest SYSTEM PUBLIC "${imgui_test_engine_SOURCE_DIR}/imgui_test_engine")
target_compile_definitions(EditorUITest PUBLIC
    IMGUI_ENABLE_TEST_ENGINE
    IMGUI_TEST_ENGINE_ENABLE_COROUTINE_STDTHREAD_IMPL=1
)

# ImGui's (with its FreeType loader), ImGuizmo's and the test engine's own sources are built without their warnings.
foreach(target EditorUI EditorUITest)
    set_source_files_properties(
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_demo.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/misc/freetype/imgui_freetype.cpp"
        "${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp"
        TARGET_DIRECTORY ${target}
        PROPERTIES COMPILE_OPTIONS -w)
    # Only Gizmo.cpp includes ImGuizmo.h.
    target_include_directories(${target} SYSTEM PRIVATE "${imguizmo_SOURCE_DIR}/src")
    set_target_properties(${target} PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_SCAN_FOR_MODULES OFF)
endforeach()
set_source_files_properties(${PRIMAL_IMGUI_TEST_ENGINE_SOURCES} TARGET_DIRECTORY EditorUITest PROPERTIES COMPILE_OPTIONS -w)

# The fonts and their licenses next to the programs (x64/<Config>/fonts/), where Theme.cpp's load_fonts() finds them.
set(PRIMAL_FONTS_DIR "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>/fonts")
add_custom_target(EditorUIFonts
    COMMAND ${CMAKE_COMMAND} -E make_directory "${PRIMAL_FONTS_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${inter_SOURCE_DIR}/extras/ttf/Inter-Regular.ttf"
        "${inter_SOURCE_DIR}/extras/ttf/Inter-SemiBold.ttf"
        "${lucide_font_SOURCE_DIR}/lucide.ttf"
        "${PRIMAL_FONTS_DIR}"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${inter_SOURCE_DIR}/LICENSE.txt" "${PRIMAL_FONTS_DIR}/Inter-LICENSE.txt"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${lucide_license_SOURCE_DIR}/LICENSE" "${PRIMAL_FONTS_DIR}/Lucide-LICENSE.txt"
    COMMENT "Copying the editor's fonts"
    VERBATIM
)
add_dependencies(EditorUI EditorUIFonts)
add_dependencies(EditorUITest EditorUIFonts)
