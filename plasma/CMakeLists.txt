find_package(Qt6 6.9 REQUIRED COMPONENTS Gui Qml Quick)
find_package(LibTaskManager REQUIRED)
find_package(KF6WindowSystem REQUIRED)
find_program(PLASMA_QMLTEST qmltestrunner HINTS /usr/lib/qt6/bin REQUIRED)

# 同一进程中的标题和通知组件只加载一份 Rust 核心和任务模型。
add_library(desktop_plasma_runtime SHARED qt/TaskSource.cpp qt/WindowTitle.cpp qt/IslandCore.cpp)
add_dependencies(desktop_plasma_runtime rust_core)
target_include_directories(desktop_plasma_runtime PRIVATE "${RUST_TARGET}/cxxbridge")
target_link_libraries(desktop_plasma_runtime PUBLIC Qt6::Qml PW::LibTaskManager
    PRIVATE Qt6::Gui "${RUST_TARGET}/release/libdesktop_plasma.a" ${CMAKE_DL_LIBS})
install(TARGETS desktop_plasma_runtime LIBRARY DESTINATION lib/desktop-enhancer)

# 使用相对路径加载共享库，旧的面板组件编号、配置和布局可继续使用。
function(panel_plugin target plugin source)
    set(directory "share/plasma/plasmoids/${plugin}/contents/ui/core")
    file(RELATIVE_PATH runtime_path "/${directory}" "/lib/desktop-enhancer")
    add_library(${target} MODULE "${source}")
    target_link_libraries(${target} PRIVATE desktop_plasma_runtime)
    set_target_properties(${target} PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plasmoids/${plugin}/contents/ui/core"
        INSTALL_RPATH "$ORIGIN/${runtime_path}")
    install(TARGETS ${target} LIBRARY DESTINATION "${directory}")
endfunction()

panel_plugin(windowtitle com.zlx.windowtitle qt/TitlePlugin.cpp)
panel_plugin(islandcore com.zlx.messageisland qt/CorePlugin.cpp)
add_library(islandglass MODULE qt/Glass.cpp)
target_link_libraries(islandglass PRIVATE Qt6::Qml Qt6::Gui KF6::WindowSystem)
set_target_properties(islandglass PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/plasmoids/com.zlx.messageisland/contents/ui/glass")
install(TARGETS islandglass LIBRARY DESTINATION share/plasma/plasmoids/com.zlx.messageisland/contents/ui/glass)
install(DIRECTORY plasmoids/ DESTINATION share/plasma/plasmoids)

file(GLOB_RECURSE assets CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "plasmoids/*" "tests/*.qml")
foreach(asset IN LISTS assets)
    configure_file("${asset}" "${asset}" COPYONLY)
endforeach()
add_test(NAME plasma_components COMMAND ${PLASMA_QMLTEST} -input "${CMAKE_CURRENT_BINARY_DIR}/tests")
set_tests_properties(plasma_components PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
