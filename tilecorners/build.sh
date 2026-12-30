#!/usr/bin/env bash
# 以固定上游提交生成独立 KWin 插件，只写入调用方指定的暂存目录。
set -euo pipefail
if [[ $# -ne 2 ]]; then
    echo "用法: $0 <KDE-Rounded-Corners Git 仓库> <暂存目录>" >&2
    exit 2
fi
base=$(cd "$(dirname "$0")" && pwd)
revision=65f568465471c6aec63d51b6520160584f81a9d6
work=$(mktemp -d "${TMPDIR:-/tmp}/tilecorners-XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT

# 1. 从指定版本读取源码，保护用户的 AUR 工作树和现有插件。
mkdir "$work/source"
git -C "$1" archive "$revision" | tar -x -C "$work/source"
patch --batch --fuzz=0 -d "$work/source" -p1 < "$base/tilecorners.patch"
cp "$base/TileCorners.h" "$work/source/src/"

# 2. 验证内角计算，再构建与本机 KWin 匹配的效果和着色器。
"${CXX:-c++}" -std=c++20 -fPIC "$base/tst_tilecorners.cpp" $(pkg-config --cflags --libs Qt6Gui) -o "$work/check"
"$work/check"
cmake -S "$work/source" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$work/build" --parallel 3 --target kwin4_effect_shapecorners shaders

# 3. 仅导出独立命名的特效及其两种 GLSL，原有设置模块继续管理圆角配置。
plugin=kwin4_effect_tilecorners.so
script="$2/share/kwin/scripts/enhancer-tilecorners"
install -Dm755 "$work/build/bin/kwin/effects/plugins/$plugin" "$script/contents/plugins/kwin/effects/plugins/$plugin"
for suffix in .frag _core.frag; do
    install -Dm644 "$work/build/src/shaders/shapecorners$suffix" "$2/share/kwin/shaders/tilecorners$suffix"
done

# 4. 将特效目录限定在 KWin 脚本内，无需向其他 Qt 应用导出插件路径。
cp -R "$base/loader/." "$script/"
"$(pkg-config --variable=libexecdir Qt6Core)/moc" $(pkg-config --cflags-only-I Qt6Qml Qt6DBus) \
    "$base/LocalCorners.cpp" -o "$work/LocalCorners.moc"
"${CXX:-c++}" -std=c++20 -O2 -fPIC -shared -I"$work" "$base/LocalCorners.cpp" \
    $(pkg-config --cflags --libs Qt6Qml Qt6DBus) -o "$work/liblocalcorners.so"
install -Dm755 "$work/liblocalcorners.so" "$script/contents/ui/core/liblocalcorners.so"
