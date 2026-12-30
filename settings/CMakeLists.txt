find_package(KWayland REQUIRED)
add_executable(desktop-enhancer-settings qt/main.cpp)
target_link_libraries(desktop-enhancer-settings PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::DBus Plasma::KWaylandClient KF6::WindowSystem)
# 独立构建也能预览同一材质，正常安装优先读取和顶栏共用的玻璃目录。
qt_add_resources(desktop-enhancer-settings ui PREFIX "/" BASE "${CMAKE_SOURCE_DIR}"
    FILES qt/Main.qml "${CMAKE_SOURCE_DIR}/glass/LiquidGlass.qml"
          "${CMAKE_SOURCE_DIR}/glass/palette/qmldir" "${CMAKE_SOURCE_DIR}/glass/palette/Wallpaper.qml"
          "${CMAKE_SOURCE_DIR}/glass/state/qmldir" "${CMAKE_SOURCE_DIR}/glass/state/Optics.qml")
install(TARGETS desktop-enhancer-settings RUNTIME DESTINATION bin)
install(FILES desktop-enhancer.desktop DESTINATION share/applications)
find_program(SETTINGS_QMLTEST qmltestrunner HINTS /usr/lib/qt6/bin REQUIRED)
add_test(NAME settings-ui COMMAND "${SETTINGS_QMLTEST}" -input "${CMAKE_CURRENT_SOURCE_DIR}/tests")
set_tests_properties(settings-ui PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")
