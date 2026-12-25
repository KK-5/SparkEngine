
set(ENGINE_ROOT_DIR "${SPARK_ROOT_DIR}/Engine")
set(THIRD_PARTY_DIR "${ENGINE_ROOT_DIR}/3rdParty")
set(ENGINE_ASSET_DIR "${ENGINE_ROOT_DIR}/Asset")


option(BUILD_TESTS "Build the tests" ON)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${BINARY_ROOT_DIR}")

add_subdirectory(3rdParty)
add_subdirectory(Code/Runtime)
add_subdirectory(Code/Editor)

# 如果启用测试，添加测试目录
if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(Code/Test)
endif()

# 拷贝 DXC 运行时 DLL 到输出目录
add_custom_target(copy_dxc_dlls ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${THIRD_PARTY_DIR}/DXC/bin/x64/dxcompiler.dll"
        "${THIRD_PARTY_DIR}/DXC/bin/x64/dxil.dll"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
    COMMENT "Copying DXC DLLs"
)

# 拷贝 PIX 事件运行时 DLL 到输出目录（标记区域需要它）
add_custom_target(copy_pix_event_dlls ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${THIRD_PARTY_DIR}/WinPixEventRuntime/bin/x64/WinPixEventRuntime.dll"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
    COMMENT "Copying WinPixEventRuntime DLL"
)

# 拷贝 UI 字体到输出目录
add_custom_target(copy_ui_fonts ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${THIRD_PARTY_DIR}/imgui/misc/fonts/Roboto-Medium.ttf"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>"
    COMMENT "Copying UI fonts"
)

# 拷贝引擎和编辑器资源到程序同目录；运行时按 exe 位置解析，不再依赖工作目录
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.26)
    set(SPARK_COPY_DIRECTORY_MODE copy_directory_if_different)
else()
    set(SPARK_COPY_DIRECTORY_MODE copy_directory)
endif()

add_custom_target(copy_runtime_assets ALL
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/Engine/Asset"
    COMMAND ${CMAKE_COMMAND} -E ${SPARK_COPY_DIRECTORY_MODE}
        "${ENGINE_ASSET_DIR}"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/Engine/Asset"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/Engine/Code/Editor/Asset"
    COMMAND ${CMAKE_COMMAND} -E ${SPARK_COPY_DIRECTORY_MODE}
        "${ENGINE_ROOT_DIR}/Code/Editor/Asset"
        "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/Engine/Code/Editor/Asset"
    COMMENT "Copying runtime assets"
)

if(TARGET SparkEditor)
    add_dependencies(SparkEditor copy_runtime_assets)
endif()
if(TARGET SparkCoreTest)
    add_dependencies(SparkCoreTest copy_runtime_assets)
endif()

# 可选：把 Project 资产也拷到输出目录，供需要自包含编辑器的打包步骤手动调用
if(EXISTS "${SPARK_ROOT_DIR}/Project/Asset")
    add_custom_target(copy_project_assets
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/Project/Asset"
        COMMAND ${CMAKE_COMMAND} -E ${SPARK_COPY_DIRECTORY_MODE}
            "${SPARK_ROOT_DIR}/Project/Asset"
            "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/$<CONFIG>/Project/Asset"
        COMMENT "Copying project assets"
    )
endif()

