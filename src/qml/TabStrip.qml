// SPDX-License-Identifier: GPL-3.0-or-later
//
// Полоса вкладок в верхней части окна, как в Firefox: значок сайта,
// заголовок, кнопка закрытия; активная вкладка — приподнятая плашка.
// Вкладки перетаскиваются мышью для изменения порядка.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.armbrowser

Rectangle {
    id: strip

    required property TabModel tabs
    required property var appWindow

    implicitHeight: Kirigami.Units.gridUnit * 2 + Kirigami.Units.smallSpacing * 2
    // Полоса вкладок темнее панели адреса — как в Firefox и Plasma.
    color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.06)

    // Окно без системной рамки: полоса вкладок служит заголовком —
    // за пустое место окно перетаскивают, справа кнопки окна.
    property bool frameless: false

    // Место под вкладки: всё, кроме кнопки новой вкладки, кнопок окна и
    // полосы, за которую можно перетащить окно.
    readonly property real tabsArea: width - newTabButton.width - (frameless ? windowControls.width + Kirigami.Units.gridUnit * 3 : 0)
                                     - Kirigami.Units.smallSpacing * 4
    readonly property real tabWidth: Math.max(Kirigami.Units.gridUnit * 5,
        Math.min(Kirigami.Units.gridUnit * 13, tabsArea / Math.max(1, tabs.count) - list.spacing))

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Kirigami.Units.smallSpacing
        anchors.rightMargin: Kirigami.Units.smallSpacing
        spacing: Kirigami.Units.smallSpacing

        ListView {
            id: list
            Layout.fillWidth: false
            Layout.preferredWidth: Math.min(strip.tabs.count * (strip.tabWidth + spacing), Math.max(0, strip.tabsArea))
            Layout.fillHeight: true
            Layout.topMargin: Kirigami.Units.smallSpacing
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            orientation: ListView.Horizontal
            spacing: Math.round(Kirigami.Units.smallSpacing / 2)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            // Прокрутка колесом, когда вкладок больше, чем помещается.
            interactive: contentWidth > width
            model: strip.tabs
            currentIndex: strip.tabs.currentIndex
            highlightFollowsCurrentItem: false
            onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)

            // Плавный сдвиг соседних вкладок при перетаскивании.
            moveDisplaced: Transition {
                NumberAnimation { properties: "x"; duration: Kirigami.Units.shortDuration }
            }
            add: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Kirigami.Units.shortDuration }
            }

            delegate: Item {
                id: slot
                required property int index
                required property string title
                required property url url
                required property bool loading
                required property bool playingAudio
                required property bool unloaded

                readonly property bool current: index === strip.tabs.currentIndex
                readonly property string tabTitle: title || i18nc("@title:tab", "Новая вкладка")

                width: strip.tabWidth
                height: ListView.view.height

                QQC2.ToolTip.text: unloaded ? i18nc("@info:tooltip", "%1\nВыгружена для экономии памяти — загрузится при открытии", tabTitle) : tabTitle
                QQC2.ToolTip.visible: hover.hovered && !drag.active
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                Accessible.role: Accessible.PageTab
                Accessible.name: tabTitle
                Accessible.selected: current

                // Сама вкладка; при перетаскивании отрывается от слота.
                Rectangle {
                    id: body
                    width: slot.width
                    height: slot.height
                    radius: Kirigami.Units.cornerRadius
                    color: slot.current ? Kirigami.Theme.backgroundColor
                         : hover.hovered ? Kirigami.ColorUtils.linearInterpolation(strip.color, Kirigami.Theme.textColor, 0.08)
                         : "transparent"
                    border.width: slot.current ? 1 : 0
                    border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.2)
                    // Плашка активной вкладки не только цветом: тень-обводка и жирный текст.
                    z: drag.active ? 10 : 0
                    opacity: drag.active ? 0.9 : 1

                    Drag.active: drag.active
                    Drag.hotSpot.x: width / 2

                    states: State {
                        when: drag.active
                        ParentChange { target: body; parent: list.contentItem }
                    }

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: Kirigami.Units.smallSpacing * 2
                        anchors.rightMargin: Kirigami.Units.smallSpacing
                        spacing: Kirigami.Units.smallSpacing

                        QQC2.BusyIndicator {
                            visible: slot.loading
                            running: visible
                            Layout.preferredWidth: Kirigami.Units.iconSizes.small
                            Layout.preferredHeight: Kirigami.Units.iconSizes.small
                            padding: 0
                        }
                        Kirigami.Icon {
                            visible: !slot.loading
                            Layout.preferredWidth: Kirigami.Units.iconSizes.small
                            Layout.preferredHeight: Kirigami.Units.iconSizes.small
                            source: {
                                Favicons.revision;
                                const icon = Favicons.iconFor(slot.url);
                                return icon.toString() !== "" ? icon : "globe";
                            }
                            fallback: "internet-web-browser"
                            // Выгруженная вкладка — приглушённая (и с подсказкой).
                            opacity: slot.unloaded ? 0.5 : 1
                        }
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: slot.tabTitle
                            elide: Text.ElideRight
                            font.weight: slot.current ? Font.DemiBold : Font.Normal
                            color: slot.unloaded ? Kirigami.Theme.disabledTextColor : Kirigami.Theme.textColor
                        }
                        Kirigami.Icon {
                            visible: slot.playingAudio
                            source: "audio-volume-high"
                            Layout.preferredWidth: Kirigami.Units.iconSizes.small
                            Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        }
                        // Крестик закрытия: блёклый, яркий под курсором.
                        // Значок и фон рисуем сами (стиль Plasma рисует
                        // значок в фоне кнопки и не даёт менять яркость).
                        QQC2.AbstractButton {
                            id: closeTab
                            text: i18nc("@action:button", "Закрыть вкладку")
                            Accessible.name: text
                            padding: 0
                            hoverEnabled: true
                            visible: slot.current || hover.hovered || slot.width > Kirigami.Units.gridUnit * 7
                            Layout.preferredWidth: Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing * 2
                            Layout.preferredHeight: Layout.preferredWidth
                            onClicked: strip.tabs.closeTab(slot.index)
                            background: Rectangle {
                                radius: Kirigami.Units.cornerRadius
                                color: Kirigami.Theme.textColor
                                opacity: closeTab.down ? 0.25 : closeTab.hovered ? 0.15 : 0
                            }
                            contentItem: Item {
                                Kirigami.Icon {
                                    anchors.centerIn: parent
                                    width: Kirigami.Units.iconSizes.small
                                    height: width
                                    source: "tab-close"
                                    fallback: "window-close"
                                    isMask: true
                                    color: Kirigami.Theme.textColor
                                    opacity: closeTab.hovered ? 1 : 0.4
                                    Behavior on opacity {
                                        NumberAnimation { duration: Kirigami.Units.shortDuration }
                                    }
                                }
                            }
                            QQC2.ToolTip.text: text + " (Ctrl+W)"
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        }
                    }
                }

                HoverHandler {
                    id: hover
                }
                TapHandler {
                    acceptedButtons: Qt.LeftButton
                    onTapped: strip.tabs.currentIndex = slot.index
                }
                // Средняя кнопка мыши закрывает вкладку, как в других браузерах.
                TapHandler {
                    acceptedButtons: Qt.MiddleButton
                    onTapped: strip.tabs.closeTab(slot.index)
                }
                DragHandler {
                    id: drag
                    target: body
                    yAxis.enabled: false
                    // Порог, чтобы обычный щелчок не начинал перетаскивание.
                    dragThreshold: Kirigami.Units.gridUnit
                    onActiveChanged: {
                        if (active) {
                            strip.tabs.currentIndex = slot.index;
                        } else {
                            // Вкладка возвращается в свой (уже новый) слот.
                            body.x = 0;
                        }
                    }
                    onTranslationChanged: {
                        if (!active)
                            return;
                        // Центр перетаскиваемой вкладки над соседним слотом — меняем местами.
                        const center = body.mapToItem(list.contentItem, body.width / 2, 0).x;
                        const target = list.indexAt(center, slot.height / 2);
                        if (target >= 0 && target !== slot.index)
                            strip.tabs.moveTab(slot.index, target);
                    }
                }
            }
        }

        QQC2.ToolButton {
            id: newTabButton
            icon.name: "list-add"
            text: i18nc("@action:button", "Новая вкладка")
            display: QQC2.AbstractButton.IconOnly
            onClicked: strip.appWindow.newTab()
            QQC2.ToolTip.text: text + " (Ctrl+T)"
            QQC2.ToolTip.visible: hovered
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }

        // Пустое место справа от вкладок: перетаскивание окна, двойной
        // щелчок — развернуть, как у заголовка окна.
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            DragHandler {
                enabled: strip.frameless
                target: null
                onActiveChanged: if (active) strip.appWindow.startSystemMove()
            }
            TapHandler {
                enabled: strip.frameless
                onDoubleTapped: strip.appWindow.visibility === Window.Maximized ? strip.appWindow.showNormal() : strip.appWindow.showMaximized()
            }
        }

        WindowControls {
            id: windowControls
            visible: strip.frameless
            Layout.fillHeight: true
            appWindow: strip.appWindow
        }
    }

    // Прокрутка вкладок колесом мыши.
    WheelHandler {
        target: null
        onWheel: event => {
            if (strip.tabs.count < 2)
                return;
            const step = event.angleDelta.y > 0 ? -1 : 1;
            strip.tabs.currentIndex = Math.max(0, Math.min(strip.tabs.count - 1, strip.tabs.currentIndex + step));
        }
    }
}
