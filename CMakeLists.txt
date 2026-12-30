cmake_minimum_required(VERSION 3.22)
project(DesktopEnhancer VERSION 1.0.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.9 REQUIRED COMPONENTS Core Gui Qml Quick DBus ShaderTools)
find_package(KF6WindowSystem REQUIRED)
find_program(CARGO cargo REQUIRED)
enable_testing()
set(RUST_TARGET "${CMAKE_BINARY_DIR}/cargo")
set(RUST_BIN "${RUST_TARGET}/release")
# 两个宿主各加载一份静态库。统一构建，避免 CXX 头文件生成与插件编译发生竞争。
add_custom_target(rust_core ALL
    COMMAND "${CARGO}" build --locked --workspace --release --target-dir "${RUST_TARGET}"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    BYPRODUCTS "${RUST_BIN}/libdesktop_plasma.a" "${RUST_BIN}/libdesktop_kwin.a"
               "${RUST_BIN}/plasma-window-gaps" "${RUST_BIN}/desktop-enhancer"
    VERBATIM)
add_test(NAME rust-rules COMMAND "${CARGO}" test --locked --workspace --target-dir "${RUST_TARGET}"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
# 两个 KWin 插件复用静态库。只保留各自调用的规则，避免热切换时解析到其他版本的 Rust 符号。
add_library(kwin_rules INTERFACE)
add_dependencies(kwin_rules rust_core)
target_include_directories(kwin_rules INTERFACE "${RUST_TARGET}/cxxbridge")
target_link_libraries(kwin_rules INTERFACE "${RUST_TARGET}/release/libdesktop_kwin.a" ${CMAKE_DL_LIBS})
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(kwin_rules INTERFACE "LINKER:--exclude-libs,libdesktop_kwin.a" "LINKER:--gc-sections")
endif()
# Plasma 和 KWin 使用独立的 QML 引擎。材质和着色器从同一安装目录读取。
set(GLASS_DIR "${CMAKE_BINARY_DIR}/desktop-enhancer/glass")
configure_file(glass/LiquidGlass.qml "${GLASS_DIR}/LiquidGlass.qml" COPYONLY)
configure_file(glass/GlassLayer.qml "${GLASS_DIR}/GlassLayer.qml" COPYONLY)
configure_file(glass/GlassText.qml "${GLASS_DIR}/GlassText.qml" COPYONLY)
configure_file(glass/state/qmldir "${GLASS_DIR}/state/qmldir" COPYONLY)
configure_file(glass/state/Optics.qml "${GLASS_DIR}/state/Optics.qml" COPYONLY)
configure_file(glass/palette/qmldir "${GLASS_DIR}/palette/qmldir" COPYONLY)
configure_file(glass/palette/Wallpaper.qml "${GLASS_DIR}/palette/Wallpaper.qml" COPYONLY)
configure_file(glass/blur/qmldir "${GLASS_DIR}/blur/qmldir" COPYONLY)
configure_file(glass/blur/islandglass.qmltypes "${GLASS_DIR}/blur/islandglass.qmltypes" COPYONLY)
add_library(islandglass MODULE glass/Glass.cpp)
target_link_libraries(islandglass PRIVATE Qt6::Qml Qt6::Gui KF6::WindowSystem)
set_target_properties(islandglass PROPERTIES LIBRARY_OUTPUT_DIRECTORY "${GLASS_DIR}/blur")
add_custom_command(OUTPUT "${GLASS_DIR}/liquid.frag.qsb"
    COMMAND Qt6::qsb --qt6 -o "${GLASS_DIR}/liquid.frag.qsb" "${CMAKE_SOURCE_DIR}/glass/liquid.frag"
    DEPENDS glass/liquid.frag VERBATIM)
add_custom_target(liquid_glass ALL DEPENDS "${GLASS_DIR}/liquid.frag.qsb")
add_dependencies(liquid_glass islandglass)
option(DESKTOP_BUILD_OPTICS "Build the optional KWin 6.8 glass effect for this machine" OFF)
if(DESKTOP_BUILD_OPTICS)
    add_subdirectory(glass/optics)
endif()
install(TARGETS islandglass LIBRARY DESTINATION share/desktop-enhancer/glass/blur COMPONENT window-switcher)
install(DIRECTORY glass/blur/ DESTINATION share/desktop-enhancer/glass/blur COMPONENT window-switcher)
install(DIRECTORY glass/state/ DESTINATION share/desktop-enhancer/glass/state COMPONENT window-switcher)
install(DIRECTORY glass/palette/ DESTINATION share/desktop-enhancer/glass/palette COMPONENT window-switcher)
install(FILES glass/LiquidGlass.qml glass/GlassLayer.qml glass/GlassText.qml "${GLASS_DIR}/liquid.frag.qsb"
    DESTINATION share/desktop-enhancer/glass COMPONENT window-switcher)
add_subdirectory(kwin)
add_subdirectory(plasma)
add_subdirectory(settings)
install(PROGRAMS "${RUST_BIN}/plasma-window-gaps" "${RUST_BIN}/desktop-enhancer" DESTINATION bin)
install(FILES gaps/plasma-window-gaps.service DESTINATION share/desktop-enhancer)
install(DIRECTORY effects/ DESTINATION share/kwin/effects)
install(DIRECTORY extras/desktopdots DESTINATION share/kwin/scripts COMPONENT desktopdots)
# 1. 安装目录与 KWin 读取的布局标识保持一致。
set(SWITCHER_SOURCE "tabbox/enhancer_liquid_preview")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SWITCHER_SOURCE}/metadata.json")
file(READ "${SWITCHER_SOURCE}/metadata.json" SWITCHER_METADATA)
string(JSON SWITCHER_ID GET "${SWITCHER_METADATA}" KPlugin Id)
set(SWITCHER_DIR "share/kwin/tabbox/${SWITCHER_ID}")
install(DIRECTORY "${SWITCHER_SOURCE}/" DESTINATION "${SWITCHER_DIR}" COMPONENT window-switcher)

# 2. KWin 会缓存已读过的共享目录。新字形组件随布局安装，避免热切换时查找新增文件失败。
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/tabbox/material/qmldir"
    CONTENT "LiquidGlass 1.0 ../../../../../desktop-enhancer/glass/LiquidGlass.qml?layout=${SWITCHER_ID}\nGlassText 1.0 GlassText.qml\n")
install(FILES "${CMAKE_BINARY_DIR}/tabbox/material/qmldir" glass/GlassText.qml
    DESTINATION "${SWITCHER_DIR}/contents/material" COMPONENT window-switcher)
