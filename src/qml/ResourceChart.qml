// SPDX-License-Identifier: GPL-3.0-or-later
//
// Наглядный вид панели ресурсов: полосы памяти и процессора относительно
// предела браузера и столбики памяти по вкладкам. Действия те же, что в
// списке: выбрать вкладку, заморозить, выгрузить.
//
// Цвета рядов — из проверенной палитры (синий и оранжевый, свои оттенки для
// светлой и тёмной темы); состояние вкладки — значком и словами, не цветом.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

ColumnLayout {
    id: chart

    required property var indicator
    required property ListModel tabsModel

    spacing: Kirigami.Units.largeSpacing

    readonly property bool darkTheme: Kirigami.ColorUtils.brightnessForColor(Kirigami.Theme.backgroundColor) === Kirigami.ColorUtils.Dark
    readonly property color seriesPages: darkTheme ? "#338ced" : "#257de0"
    readonly property color seriesUi: darkTheme ? "#e76624" : "#f47230"
    readonly property color track: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.12)
    readonly property int barHeight: Kirigami.Units.gridUnit * 0.75
    readonly property int gap: 2

    // Самая «тяжёлая» вкладка задаёт масштаб столбиков.
    readonly property real maxTabMemory: {
        let m = 1;
        for (let i = 0; i < tabsModel.count; ++i)
            m = Math.max(m, tabsModel.get(i).memory);
        return m;
    }

    function fmtBytes(b) {
        return Qt.locale().formattedDataSize(Math.max(0, Math.round(Number(b) || 0)), 1, Locale.DataSizeTraditionalFormat);
    }
    function fmtCores(c) {
        return Number(c || 0).toLocaleString(Qt.locale(), "f", 1);
    }

    // Полоса «занято из предела» с подписью над ней.
    component Meter: ColumnLayout {
        id: meter
        property string caption
        property string valueText
        property string tip
        default property alias segments: fill.data
        spacing: Kirigami.Units.smallSpacing
        Layout.fillWidth: true

        RowLayout {
            Layout.fillWidth: true
            QQC2.Label {
                Layout.fillWidth: true
                text: meter.caption
            }
            QQC2.Label {
                text: meter.valueText
                opacity: 0.8
            }
        }
        Rectangle {
            id: trackRect
            Layout.fillWidth: true
            Layout.preferredHeight: chart.barHeight
            radius: 4
            color: chart.track
            Row {
                id: fill
                anchors.fill: parent
                spacing: chart.gap
            }
            HoverHandler { id: meterHover }
            QQC2.ToolTip.visible: meterHover.hovered && meter.tip !== ""
            QQC2.ToolTip.text: meter.tip
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }
    }

    // --- Память: страницы и интерфейс с сетью, из предела браузера ---
    Meter {
        id: memoryMeter
        readonly property real cap: Math.max(1, Resources.memoryCap)
        caption: i18nc("@label", "Память браузера")
        valueText: i18nc("@info %1 used %2 cap", "%1 из %2", chart.fmtBytes(Resources.memoryUsed), chart.fmtBytes(Resources.memoryCap))
        tip: i18nc("@info:tooltip", "Страницы: %1\nИнтерфейс и сеть: %2\nиз них видеопамять: %3",
                   chart.fmtBytes(Resources.pagesMemory), chart.fmtBytes(Resources.uiMemory),
                   Resources.gpuMemory < 0 ? i18nc("@info", "н/д") : chart.fmtBytes(Resources.gpuMemory))
        Rectangle {
            height: parent.height
            width: Math.max(0, Math.min(1, Resources.pagesMemory / memoryMeter.cap) * (parent.width - chart.gap))
            radius: 4
            color: chart.seriesPages
        }
        Rectangle {
            height: parent.height
            width: Math.max(0, Math.min(1, Resources.uiMemory / memoryMeter.cap) * (parent.width - chart.gap))
            radius: 4
            color: chart.seriesUi
        }
    }
    // Легенда: два ряда, цвет рядом с названием.
    RowLayout {
        spacing: Kirigami.Units.largeSpacing
        Repeater {
            model: [
                { name: i18nc("@label", "страницы"), color: chart.seriesPages, value: Resources.pagesMemory },
                { name: i18nc("@label", "интерфейс и сеть"), color: chart.seriesUi, value: Resources.uiMemory },
            ]
            delegate: RowLayout {
                required property var modelData
                spacing: Kirigami.Units.smallSpacing
                Rectangle {
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 0.6
                    Layout.preferredHeight: Kirigami.Units.gridUnit * 0.6
                    radius: 2
                    color: modelData.color
                }
                QQC2.Label {
                    text: modelData.name + " " + chart.fmtBytes(modelData.value)
                    font: Kirigami.Theme.smallFont
                }
            }
        }
    }

    // --- Процессор ---
    Meter {
        id: cpuMeter
        caption: i18nc("@label", "Процессор браузера")
        valueText: i18nc("@info", "%1 из %2 ядер", chart.fmtCores(Resources.cpuCoresUsed), Resources.cpuCores)
        tip: i18nc("@info:tooltip", "Ожидание ресурсов: память %1 %, процессор %2 %",
                   Math.round(Resources.memoryPressure), Math.round(Resources.cpuPressure))
        Rectangle {
            height: parent.height
            width: Math.max(0, Math.min(1, Resources.cpuCoresUsed / Math.max(1, Resources.cpuCores))) * parent.width
            radius: 4
            color: chart.seriesPages
        }
    }

    Kirigami.Separator {
        Layout.fillWidth: true
    }

    Kirigami.Heading {
        level: 3
        text: i18nc("@title", "Память по вкладкам")
    }

    ListView {
        id: bars
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(contentHeight, Kirigami.Units.gridUnit * 12)
        clip: true
        model: chart.tabsModel
        spacing: Kirigami.Units.smallSpacing
        QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

        delegate: QQC2.ItemDelegate {
            id: bar
            required property var model
            width: ListView.view ? ListView.view.width : 0
            onClicked: chart.indicator.tabs.currentIndex = bar.model.tabIndex

            readonly property string stateText: bar.model.unloaded ? i18nc("@info:status", "выгружена")
                : bar.model.frozen ? i18nc("@info:status", "заморожена")
                : bar.model.playingAudio ? i18nc("@info:status", "звук")
                : ""

            QQC2.ToolTip.visible: hovered
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
            QQC2.ToolTip.text: bar.model.title + "\n"
                + (bar.model.unloaded ? i18nc("@info:status", "Выгружена: память освобождена")
                   : i18nc("@info:tooltip %1 memory %2 cores", "Память: %1\nПроцессор: %2 ядра", chart.fmtBytes(bar.model.memory), chart.fmtCores(bar.model.cpu)))

            contentItem: ColumnLayout {
                spacing: Math.round(Kirigami.Units.smallSpacing / 2)
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    Kirigami.Icon {
                        Layout.preferredWidth: Kirigami.Units.iconSizes.small
                        Layout.preferredHeight: Kirigami.Units.iconSizes.small
                        source: bar.model.unloaded ? "media-eject"
                              : bar.model.frozen ? "media-playback-pause"
                              : bar.model.playingAudio ? "audio-volume-high"
                              : "internet-web-browser"
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: bar.model.title
                        elide: Text.ElideRight
                        font.bold: bar.model.current
                    }
                    QQC2.Label {
                        text: bar.model.unloaded ? bar.stateText
                            : (bar.stateText !== "" ? bar.stateText + " · " : "") + chart.fmtBytes(bar.model.memory)
                        font: Kirigami.Theme.smallFont
                        opacity: 0.8
                    }
                    QQC2.ToolButton {
                        icon.name: "media-playback-pause"
                        text: i18nc("@action:button", "Заморозить")
                        display: QQC2.AbstractButton.IconOnly
                        visible: !bar.model.current && !bar.model.unloaded && !bar.model.frozen
                        onClicked: Resources.freezeTab(bar.model.tabIndex)
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                    QQC2.ToolButton {
                        icon.name: "media-eject"
                        text: i18nc("@action:button", "Выгрузить")
                        display: QQC2.AbstractButton.IconOnly
                        visible: !bar.model.current && !bar.model.unloaded
                        onClicked: Resources.unloadTab(bar.model.tabIndex)
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                }
                // Столбик памяти вкладки относительно самой «тяжёлой».
                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.round(chart.barHeight * 0.6)
                    radius: 4
                    color: chart.track
                    Rectangle {
                        anchors.left: parent.left
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        width: bar.model.unloaded ? 0 : parent.width * Math.min(1, bar.model.memory / chart.maxTabMemory)
                        radius: 4
                        color: chart.seriesPages
                        opacity: bar.model.frozen ? 0.5 : 1
                        Behavior on width {
                            NumberAnimation { duration: Kirigami.Units.shortDuration }
                        }
                    }
                }
            }
        }
    }
}
