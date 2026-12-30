import QtQuick
import QtQuick.Controls
import org.kde.kirigami as Kirigami

Kirigami.FormLayout {
    property alias cfg_fixedLength: limit.value
    property alias cfg_fontSize: sizeBox.value
    property alias cfg_customSize: iconBox.value
    property alias cfg_closeAllowed: closeBox.checked
    property alias cfg_maxminAllowed: maximizeBox.checked
    property alias cfg_scrollAllowed: wheelBox.checked

    SpinBox { id: limit; Kirigami.FormData.label: "最大宽度（像素）"; from: 100; to: 3000; editable: true }
    SpinBox { id: sizeBox; Kirigami.FormData.label: "字号（像素）"; from: 8; to: 48 }
    SpinBox { id: iconBox; Kirigami.FormData.label: "图标大小（像素）"; from: 0; to: 64 }
    CheckBox { id: maximizeBox; text: "双击最大化或还原" }
    CheckBox { id: closeBox; text: "中键关闭当前显示的窗口" }
    CheckBox { id: wheelBox; text: "启用本屏滚轮操作" }
}
