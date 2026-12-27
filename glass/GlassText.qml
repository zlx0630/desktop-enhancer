import QtQuick

// 字体家族跟随桌面设置，字号、字色和选中状态仍由各组件决定
Text {
    font.family: Qt.application.font.family
    font.weight: Font.Medium
    font.styleName: "Medium"
    renderType: Text.NativeRendering
}
