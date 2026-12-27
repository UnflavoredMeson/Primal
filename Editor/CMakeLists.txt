# Copyright (c) 2026 Charles Smith
# Distributed under the MIT license. See the LICENSE file in the project root for more information.
#
# The editor, a C++ program on Dear ImGui that links the engine library. On Windows: the .vcxproj files next to these.
# Its layers (checked by Tools/check_layers.py): Model (no UI), UI (the only one with ImGui), Panels, App (the program).

add_subdirectory(UI)

# EditorCore: the model and the panels, a static library. It uses only the UI layer's headers: the program that links
# it links EditorUI too, and the unit tests EditorUITest.
add_library(EditorCore STATIC
    Model/AssetFile.cpp
    Model/AssetLibrary.cpp
    Model/BackgroundJob.cpp
    Model/Import.cpp
    Model/ImportJobs.cpp
    Model/ImportRows.cpp
    Model/ImportSettings.cpp
    Model/ProjectAssets.cpp
    Model/ClassFields.cpp
    Model/ClassProbe.cpp
    Model/EditorCamera.cpp
    Model/ViewLayout.cpp
    Model/ViewportState.cpp
    Model/EditorContent.cpp
    Model/EditorSettings.cpp
    Model/Edits.cpp
    Model/FieldValues.cpp
    Model/FileFormat.cpp
    Model/FileNames.cpp
    Model/FrameStats.cpp
    Model/GizmoDrag.cpp
    Model/Guid.cpp
    Model/History.cpp
    Model/JsonFile.cpp
    Model/LogView.cpp
    Model/NewActor.cpp
    Model/PrefabEditing.cpp
    Model/PrefabEdits.cpp
    Model/PrefabInstances.cpp
    Model/NewProject.cpp
    Model/PartComponents.cpp
    Model/PathText.cpp
    Model/PendingFile.cpp
    Model/Project.cpp
    Model/ProjectActions.cpp
    Model/RecentProjects.cpp
    Model/Scene.cpp
    Model/SceneFile.cpp
    Model/SceneMarkers.cpp
    Model/SceneMeshes.cpp
    Model/SharedValues.cpp
    Model/ActorCopies.cpp
    Model/SceneView.cpp
    Model/Selection.cpp
    Model/ViewMath.cpp
    Model/ViewportPicking.cpp
    Model/WorldTransforms.cpp
    Panels/AssetsPanel.cpp
    Panels/Details.cpp
    Panels/EditorUi.cpp
    Panels/FieldEditor.cpp
    Panels/ImportWindow.cpp
    Panels/LogPanel.cpp
    Panels/Outliner.cpp
    Panels/ProjectBrowser.cpp
    Panels/Registry.cpp
    Panels/Viewport.cpp
)
target_include_directories(EditorCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(EditorCore SYSTEM PUBLIC "${nlohmann_json_SOURCE_DIR}")
# ContentTools imports files into the project.
target_link_libraries(EditorCore PUBLIC EditorUIHeaders PUBLIC ContentTools)
set_target_properties(EditorCore PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_SCAN_FOR_MODULES OFF)
# The one that imports a module of the engine. Its jobs::Counter is hidden, and GCC refuses a visible struct around it.
set_source_files_properties(Model/BackgroundJob.cpp
    PROPERTIES CXX_SCAN_FOR_MODULES ON COMPILE_OPTIONS -fvisibility=hidden)

# The project templates next to the programs (x64/<Config>/ProjectTemplates/).
add_custom_target(EditorProjectTemplates
    COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/ProjectTemplates"
        "${PROJECT_SOURCE_DIR}/x64/$<CONFIG>/ProjectTemplates"
    COMMENT "Copying the project templates"
    VERBATIM
)
add_dependencies(EditorCore EditorProjectTemplates)

add_executable(PrimalEditor App/EditorApp.cpp App/Main.cpp)
target_link_libraries(PrimalEditor PRIVATE EditorCore EditorUI ShaderCompiler)
add_dependencies(PrimalEditor EngineShaders)
