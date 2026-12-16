// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

RowLayout {
    id: strip

    required property TabModel tabs
    required property var appWindow

    spacing: 0

    QQC2.TabBar {
        id: bar
        Layout.fillWidth: true
        currentIndex: strip.tabs.currentIndex
        onCurrentIndexChanged: strip.tabs.currentIndex = currentIndex

        Repeater {
            model: strip.tabs
            delegate: QQC2.TabButton {
                id: tabButton
                required property int index
                required property string title
                required property bool loading
                required property bool playingAudio
                required property bool unloaded

                width: Math.max(Kirigami.Units.gridUnit * 6,
                                Math.min(Kirigami.Units.gridUnit * 14, bar.width / Math.max(1, strip.tabs.count)))
                // Текст рисует собственный contentItem. Свойство text оставлено
                // пустым: стиль Plasma рисует его ещё раз в фоне кнопки.
                readonly property string tabTitle: title || i18nc("@title:tab", "Новая вкладка")
                text: ""
                Accessible.name: tabTitle
                QQC2.ToolTip.text: unloaded ? i18nc("@info:tooltip", "%1\nВыгружена для экономии памяти — откроется заново при переходе", tabTitle) : tabTitle
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                contentItem: RowLayout {
                    spacing: Kirigami.Units.smallSpacing

                    QQC2.BusyIndicator {
                        visible: tabButton.loading
                        running: visible
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    }
                    Kirigami.Icon {
                        visible: !tabButton.loading && (tabButton.playingAudio || tabButton.unloaded)
                        source: tabButton.playingAudio ? "audio-volume-high" : "media-playback-paused"
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: tabButton.tabTitle
                        elide: Text.ElideRight
                        // Выгруженная вкладка — приглушённым цветом и значком (не только цветом).
                        color: tabButton.unloaded ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.textColor
                    }
                    QQC2.ToolButton {
                        icon.name: "tab-close"
                        icon.width: Kirigami.Units.iconSizes.small
                        icon.height: Kirigami.Units.iconSizes.small
                        text: i18nc("@action:button", "Закрыть вкладку")
                        display: QQC2.AbstractButton.IconOnly
                        flat: true
                        padding: 0
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing * 2
                        Layout.preferredHeight: Layout.preferredWidth
                        onClicked: strip.tabs.closeTab(tabButton.index)
                    }
                }

                // Средняя кнопка мыши закрывает вкладку, как в других браузерах.
                TapHandler {
                    acceptedButtons: Qt.MiddleButton
                    onTapped: strip.tabs.closeTab(tabButton.index)
                }
            }
        }
    }

    QQC2.ToolButton {
        icon.name: "tab-new"
        text: i18nc("@action:button", "Новая вкладка")
        display: QQC2.AbstractButton.IconOnly
        onClicked: strip.appWindow.newTab()
        QQC2.ToolTip.text: text + " (Ctrl+T)"
        QQC2.ToolTip.visible: hovered
        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
    }
}
