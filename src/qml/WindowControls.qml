// SPDX-License-Identifier: GPL-3.0-or-later
//
// Кнопки окна на полосе вкладок, когда вкладки стоят в заголовке
// (окно без системной рамки, как Firefox).
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami

RowLayout {
    id: controls

    required property var appWindow
    readonly property bool maximized: appWindow.visibility === Window.Maximized

    spacing: 0

    component WindowButton: QQC2.ToolButton {
        display: QQC2.AbstractButton.IconOnly
        flat: true
        Layout.fillHeight: true
        Layout.preferredWidth: Kirigami.Units.gridUnit * 2
        QQC2.ToolTip.text: text
        QQC2.ToolTip.visible: hovered
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
    }

    WindowButton {
        icon.name: "window-minimize-symbolic"
        text: i18nc("@action:button", "Свернуть")
        onClicked: controls.appWindow.showMinimized()
    }
    WindowButton {
        icon.name: controls.maximized ? "window-restore-symbolic" : "window-maximize-symbolic"
        text: controls.maximized ? i18nc("@action:button", "Восстановить") : i18nc("@action:button", "Развернуть")
        onClicked: controls.maximized ? controls.appWindow.showNormal() : controls.appWindow.showMaximized()
    }
    WindowButton {
        id: closeButton
        icon.name: "window-close-symbolic"
        text: i18nc("@action:button", "Закрыть")
        onClicked: controls.appWindow.close()
        // Как в Breeze: при наведении кнопка закрытия красная (и значок
        // белый), а не только меняет цвет.
        background: Rectangle {
            color: closeButton.hovered ? Kirigami.Theme.negativeTextColor : "transparent"
            radius: Kirigami.Units.cornerRadius
        }
        icon.color: hovered ? "white" : Kirigami.Theme.textColor
    }
}
