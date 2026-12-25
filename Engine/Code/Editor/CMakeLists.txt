
set(TARGET_NAME SparkEditor)

add_executable(${TARGET_NAME}
    UI/Private/MenuBar.cpp
    UI/Private/BottomPanel.cpp
    UI/Private/SceneView.cpp
    UI/Private/Inspector.cpp
    UI/Private/ComponentView.cpp
    UI/Private/EditorTheme.cpp
    UI/Private/EditorIcons.cpp
    UI/Private/ImGuiInput.cpp
    UI/Private/FieldWidgets.cpp
    UI/Private/MaterialUI.cpp
    UI/Private/MaterialSlot.cpp
    UI/Private/MaterialWindow.cpp
    UI/Private/ProjectSettingsPanel.cpp
    UI/Private/FileDialog.cpp
    UI/Private/Toolbar.cpp
    UI/Private/WelcomeScreen.cpp
    UI/Private/WindowButtons.cpp
    UI/Private/WindowChrome.cpp
    Handler/AssetHandler.cpp
    Handler/ComponentAssetResolver.cpp
    UI/EditorWindow.cpp
    UI/EditorUI.cpp
    Input/EditorInput.cpp
    Project/ProjectSystem.cpp
    Scene/SceneCommands.cpp
    Editor.cpp
    main.cpp
)

target_link_libraries(${TARGET_NAME}
    PRIVATE
        glfw
        ImGui
        SparkRuntime
)

if(WIN32)
    # SetWindowSubclass for WindowChrome; COM/shell for the temporary project folder picker
    # (TODO_EditorFileBrowser.md) and the per-user settings directory.
    target_link_libraries(${TARGET_NAME} PRIVATE comctl32 ole32 uuid shell32)
endif()

target_include_directories(
  ${TARGET_NAME}
  PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>)

set_target_properties(${TARGET_NAME} PROPERTIES
    FOLDER "SparkEditor"
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    VS_DEBUGGER_COMMAND_ARGUMENTS "--project \"${CMAKE_SOURCE_DIR}/Project\""
)

