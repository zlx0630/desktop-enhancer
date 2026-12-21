find_package(Qt6 REQUIRED COMPONENTS Core DBus Gui Qml Quick)
add_library(desktopkwin MODULE qt/Layout.cpp ../power/DesktopPower.cpp)
add_dependencies(desktopkwin rust_core)
target_include_directories(desktopkwin PRIVATE "${RUST_TARGET}/cxxbridge")
target_link_libraries(desktopkwin PRIVATE Qt6::Gui Qt6::Qml Qt6::DBus
    "${RUST_TARGET}/release/libdesktop_kwin.a" ${CMAKE_DL_LIBS})
set_target_properties(desktopkwin PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/package/contents/ui/core")

file(GLOB_RECURSE files CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "package/*" "tests/*")
foreach(file IN LISTS files)
    configure_file("${file}" "${file}" COPYONLY)
endforeach()
install(DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/package/" DESTINATION share/kwin/scripts/desktop-enhancer)

find_program(KWIN_QMLTEST qmltestrunner HINTS /usr/lib/qt6/bin REQUIRED)
add_test(NAME kwin-layout COMMAND "${KWIN_QMLTEST}"
    -import "${CMAKE_CURRENT_BINARY_DIR}/tests" -input "${CMAKE_CURRENT_BINARY_DIR}/tests")
set_tests_properties(kwin-layout PROPERTIES ENVIRONMENT
    "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;XDG_CONFIG_HOME=${CMAKE_CURRENT_BINARY_DIR}/test-config;DBUS_SESSION_BUS_ADDRESS=unix:path=${CMAKE_CURRENT_BINARY_DIR}/no-bus")
