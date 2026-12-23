# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# EditorUI: the editor's UI layer, the only editor code that includes imgui.h. A static library with Dear ImGui's
# sources (downloaded at configure time, cmake/PrimalDependencies.cmake) and the ImGui backend. On Windows:
# EditorUI.vcxproj.

set(PRIMAL_IMGUI_SOURCES
    "${imgui_SOURCE_DIR}/imgui.cpp"
    "${imgui_SOURCE_DIR}/imgui_demo.cpp"
    "${imgui_SOURCE_DIR}/imgui_draw.cpp"
    "${imgui_SOURCE_DIR}/imgui_tables.cpp"
    "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
)

add_library(EditorUI STATIC ImGuiBackend.cpp ${PRIMAL_IMGUI_SOURCES})
target_include_directories(EditorUI PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
# A system include: the warnings of ImGui's headers don't fail -Werror in the code that includes them.
target_include_directories(EditorUI SYSTEM PUBLIC "${imgui_SOURCE_DIR}")
# ImGuiConfig.h is ImGui's user configuration, for ImGui's sources and every file that includes imgui.h.
target_compile_definitions(EditorUI PUBLIC IMGUI_USER_CONFIG="ImGuiConfig.h")
target_link_libraries(EditorUI PUBLIC Engine)
# ImGui's own sources are built without their warnings.
set_source_files_properties(${PRIMAL_IMGUI_SOURCES} PROPERTIES COMPILE_OPTIONS -w)
set_target_properties(EditorUI PROPERTIES CXX_SCAN_FOR_MODULES OFF)
