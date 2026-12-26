import QtQuick

// 玻璃界面共用同一款字形，字号、字色和选中状态仍由各组件决定。
Text {
    font.family: "MiSans"
    font.weight: Font.Medium
    font.styleName: "Medium"
    renderType: Text.NativeRendering
}
