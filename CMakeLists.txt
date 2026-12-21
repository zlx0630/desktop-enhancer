cmake_minimum_required(VERSION 3.22)
project(DesktopEnhancer VERSION 1.0.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
find_package(Qt6 6.9 REQUIRED COMPONENTS Core Gui Qml Quick DBus)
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
add_subdirectory(kwin)
add_subdirectory(plasma)
add_subdirectory(settings)
install(PROGRAMS "${RUST_BIN}/plasma-window-gaps" "${RUST_BIN}/desktop-enhancer" DESTINATION bin)
install(FILES gaps/plasma-window-gaps.service DESTINATION share/desktop-enhancer)
install(DIRECTORY effects/ DESTINATION share/kwin/effects)
