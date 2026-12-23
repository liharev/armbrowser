// SPDX-License-Identifier: GPL-3.0-or-later
//
// Индикатор загрузки ресурсов, выделенных браузеру. Показывает процент по
// самому загруженному ресурсу (память или процессор); по нажатию открывает
// подробности и потребление по вкладкам.
//
// По HIG цвет не должен быть единственным носителем смысла, поэтому кроме
// цвета полосы есть число и значок предупреждения.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

QQC2.ToolButton {
    id: indicator

    required property TabModel tabs

    readonly property int load: Resources.load
    readonly property int level: Resources.level
    readonly property color levelColor: level === Resources.Critical ? Kirigami.Theme.negativeTextColor
                                      : level === Resources.Warning ? Kirigami.Theme.neutralTextColor
                                      : Kirigami.Theme.positiveTextColor

    function formatBytes(bytes) {
        const n = Number(bytes);
        if (!isFinite(n) || n < 0)
            return i18nc("@info value is unknown", "н/д");
        return Qt.locale().formattedDataSize(Math.round(n), 1, Locale.DataSizeTraditionalFormat);
    }
    function formatCores(cores) {
        return Number(cores || 0).toLocaleString(Qt.locale(), "f", 1);
    }

    // Строки панели подробностей: подпись справа, значение слева.
    component InfoCaption: QQC2.Label {
        property bool sub: false
        Layout.alignment: Qt.AlignRight | Qt.AlignTop
        Layout.leftMargin: sub ? Kirigami.Units.gridUnit : 0
        horizontalAlignment: Text.AlignRight
        opacity: sub ? 0.8 : 1
    }
    component InfoValue: QQC2.Label {
        property bool sub: false
        Layout.fillWidth: true
        Layout.alignment: Qt.AlignTop
        wrapMode: Text.Wrap
        opacity: sub ? 0.8 : 1
    }

    // Содержимое рисует contentItem; text пустой, иначе стиль Plasma
    // нарисует его поверх (как это было в первой версии).
    text: ""
    Accessible.name: i18nc("@action:button %1 is percent", "Ресурсы: %1 %", load)
    down: details.visible
    onClicked: details.visible ? details.close() : details.open()

    Accessible.description: tooltipText.text

    contentItem: RowLayout {
        spacing: Kirigami.Units.smallSpacing

        Kirigami.Icon {
            Layout.preferredWidth: Kirigami.Units.iconSizes.small
            Layout.preferredHeight: Kirigami.Units.iconSizes.small
            source: indicator.level === Resources.Normal ? "speedometer" : "data-warning"
            fallback: indicator.level === Resources.Normal ? "utilities-system-monitor" : "dialog-warning"
            color: indicator.level === Resources.Normal ? Kirigami.Theme.textColor : indicator.levelColor
            isMask: indicator.level !== Resources.Normal
        }

        ColumnLayout {
            spacing: Math.round(Kirigami.Units.smallSpacing / 2)

            QQC2.Label {
                Layout.alignment: Qt.AlignHCenter
                text: i18nc("@info:status %1 is percent", "%1 %", indicator.load)
                font: Kirigami.Theme.smallFont
                // Ширина под «100 %», чтобы панель не прыгала при смене цифр.
                Layout.minimumWidth: metrics.advanceWidth
                horizontalAlignment: Text.AlignHCenter
                TextMetrics {
                    id: metrics
                    font: Kirigami.Theme.smallFont
                    text: "100 %"
                }
            }

            // Полоса заполнения бюджета.
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.round(Kirigami.Units.smallSpacing / 2) + 1
                radius: height / 2
                color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.15)

                Rectangle {
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: parent.width * Math.min(1, indicator.load / 100)
                    radius: parent.radius
                    color: indicator.levelColor
                    Behavior on width {
                        NumberAnimation { duration: Kirigami.Units.shortDuration }
                    }
                }
            }
        }
    }

    QQC2.ToolTip.visible: hovered && !details.visible
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
    QQC2.ToolTip.text: tooltipText.text

    Text {
        id: tooltipText
        visible: false
        text: i18nc("@info:tooltip", "Браузер использует %1 % своего предела.\nПамять: %2 из %3\nПроцессор: %4 из %5 ядер",
                    indicator.load,
                    indicator.formatBytes(Resources.memoryUsed), indicator.formatBytes(Resources.memoryCap),
                    indicator.formatCores(Resources.cpuCoresUsed), Resources.cpuCores)
              + (Resources.systemMemoryLow ? "\n" + i18nc("@info:tooltip", "В системе мало свободной памяти: фоновые вкладки заморожены.") : "")
    }

    // Вкладки для панели: ListModel, обновляемый на месте по uid вкладки.
    // Раньше список получал новый массив раз в секунду, ListView пересоздавал
    // строки и сам возвращался в начало.
    ListModel {
        id: tabsModel
    }
    function syncTabs() {
        const stats = Resources.tabStats;
        for (let i = 0; i < stats.length; ++i) {
            const s = stats[i];
            const row = {
                uid: s.uid, tabIndex: s.index, title: s.title || "", memory: Number(s.memory) || 0,
                cpu: Number(s.cpu) || 0, frozen: !!s.frozen, unloaded: !!s.unloaded,
                current: !!s.current, playingAudio: !!s.playingAudio,
            };
            let j = i;
            while (j < tabsModel.count && tabsModel.get(j).uid !== s.uid)
                ++j;
            if (j === tabsModel.count)
                tabsModel.insert(i, row);
            else {
                if (j !== i)
                    tabsModel.move(j, i, 1);
                tabsModel.set(i, row);
            }
        }
        if (tabsModel.count > stats.length)
            tabsModel.remove(stats.length, tabsModel.count - stats.length);
    }
    Connections {
        target: Resources
        enabled: details.visible
        function onStatsChanged() { indicator.syncTabs(); }
    }

    QQC2.Popup {
        id: details
        onAboutToShow: indicator.syncTabs()
        y: indicator.height
        x: indicator.width - width
        width: Kirigami.Units.gridUnit * 26
        padding: Kirigami.Units.largeSpacing
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.mediumSpacing

            Kirigami.Heading {
                level: 4
                text: i18nc("@title", "Ресурсы браузера")
            }

            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: !Resources.cgroupsActive
                type: Kirigami.MessageType.Information
                text: i18nc("@info", "Ограничения системы недоступны (%1). Браузер всё равно следит за бюджетом и замораживает фоновые вкладки, но не может ограничить их процессор.", Resources.cgroupsError)
            }

            // Два вида: текстом и наглядной схемой, с одинаковыми действиями.
            QQC2.TabBar {
                id: viewBar
                Layout.fillWidth: true
                QQC2.TabButton {
                    icon.name: "view-list-text"
                    text: i18nc("@title:tab", "Список")
                }
                QQC2.TabButton {
                    icon.name: "office-chart-bar"
                    text: i18nc("@title:tab", "Схема")
                }
            }

            StackLayout {
                Layout.fillWidth: true
                currentIndex: viewBar.currentIndex

                // --- Список ---
                ColumnLayout {
                    spacing: Kirigami.Units.mediumSpacing

                    // Обычная сетка, а не Kirigami.FormLayout: тот при длинном
                    // значении сам переходит в «узкий» режим (подписи над
                    // значениями, со сдвигом), и панель периодически перекашивало.
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: Kirigami.Units.largeSpacing
                        rowSpacing: Kirigami.Units.smallSpacing

                        InfoCaption { text: i18nc("@label", "Память:") }
                        InfoValue { text: i18nc("@info %1 used %2 cap", "%1 из %2", indicator.formatBytes(Resources.memoryUsed), indicator.formatBytes(Resources.memoryCap)) }

                        InfoCaption { sub: true; text: i18nc("@label", "страницы:") }
                        InfoValue { sub: true; text: indicator.formatBytes(Resources.pagesMemory) }

                        InfoCaption { sub: true; text: i18nc("@label", "интерфейс и сеть:") }
                        InfoValue { sub: true; text: indicator.formatBytes(Resources.uiMemory) }

                        InfoCaption { sub: true; text: i18nc("@label", "из них видеопамять:") }
                        InfoValue { sub: true; text: indicator.formatBytes(Resources.gpuMemory) }

                        InfoCaption { text: i18nc("@label", "Свободно в системе:") }
                        InfoValue {
                            text: Resources.systemMemoryLow
                                  ? i18nc("@info %1 size", "%1 — мало, фоновые вкладки заморожены", indicator.formatBytes(Resources.systemAvailable))
                                  : indicator.formatBytes(Resources.systemAvailable)
                            color: Resources.systemMemoryLow ? Kirigami.Theme.neutralTextColor : Kirigami.Theme.textColor
                        }

                        InfoCaption { text: i18nc("@label", "Процессор:") }
                        InfoValue { text: i18nc("@info", "%1 из %2 ядер", indicator.formatCores(Resources.cpuCoresUsed), Resources.cpuCores) }

                        InfoCaption { text: i18nc("@label", "Загрузка GPU:") }
                        InfoValue {
                            text: Resources.gpuLoad < 0 ? i18nc("@info", "н/д")
                                : Resources.gpuLoadIsBrowserOnly ? i18nc("@info", "%1 % (браузер)", Resources.gpuLoad)
                                : i18nc("@info", "%1 % (вся система)", Resources.gpuLoad)
                        }

                        InfoCaption { text: i18nc("@label", "Ожидание ресурсов:") }
                        InfoValue {
                            text: i18nc("@info %1 memory %2 cpu", "память %1 %, процессор %2 %",
                                        Math.round(Resources.memoryPressure), Math.round(Resources.cpuPressure))
                        }
                    }

                    Kirigami.Separator {
                        Layout.fillWidth: true
                    }

                    Kirigami.Heading {
                        level: 5
                        text: i18nc("@title", "Вкладки")
                    }

                    ListView {
                        id: tabList
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(contentHeight, Kirigami.Units.gridUnit * 12)
                        clip: true
                        // Модель обновляется на месте (syncTabs), поэтому прокрутка
                        // остаётся там, где её оставили, пока панель открыта.
                        model: tabsModel
                        QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

                        delegate: QQC2.ItemDelegate {
                            id: row
                            required property var model
                            readonly property var modelData: model
                            width: ListView.view ? ListView.view.width : 0
                            // Свои копии форматирования: делегаты пересоздаются каждую
                            // секунду, и при удалении ссылки наружу уже не работают.
                            function fmtBytes(b) {
                                return Qt.locale().formattedDataSize(Math.max(0, Math.round(Number(b) || 0)), 1, Locale.DataSizeTraditionalFormat);
                            }
                            function fmtCores(c) {
                                return Number(c || 0).toLocaleString(Qt.locale(), "f", 1);
                            }
                            onClicked: indicator.tabs.currentIndex = modelData.tabIndex

                            contentItem: RowLayout {
                                spacing: Kirigami.Units.smallSpacing

                                Kirigami.Icon {
                                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                    source: row.modelData.unloaded ? "media-eject"
                                          : row.modelData.frozen ? "media-playback-pause"
                                          : row.modelData.playingAudio ? "audio-volume-high"
                                          : "internet-web-browser"
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0
                                    QQC2.Label {
                                        Layout.fillWidth: true
                                        text: row.modelData.title
                                        elide: Text.ElideRight
                                        font.bold: row.modelData.current
                                    }
                                    QQC2.Label {
                                        Layout.fillWidth: true
                                        font: Kirigami.Theme.smallFont
                                        opacity: 0.7
                                        text: row.modelData.unloaded ? i18nc("@info:status", "Выгружена")
                                            : row.modelData.frozen ? i18nc("@info:status %1 memory", "Заморожена · %1", row.fmtBytes(row.modelData.memory))
                                            : row.modelData.memory > 0 ? i18nc("@info:status %1 memory %2 cores", "%1 · %2 ядра", row.fmtBytes(row.modelData.memory), row.fmtCores(row.modelData.cpu))
                                            : i18nc("@info:status", "Работает")
                                    }
                                }
                                QQC2.ToolButton {
                                    icon.name: "media-playback-pause"
                                    text: i18nc("@action:button", "Заморозить")
                                    display: QQC2.AbstractButton.IconOnly
                                    visible: !row.modelData.current && !row.modelData.unloaded && !row.modelData.frozen
                                    onClicked: Resources.freezeTab(row.modelData.tabIndex)
                                    QQC2.ToolTip.text: text
                                    QQC2.ToolTip.visible: hovered
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                }
                                QQC2.ToolButton {
                                    icon.name: "media-eject"
                                    text: i18nc("@action:button", "Выгрузить")
                                    display: QQC2.AbstractButton.IconOnly
                                    visible: !row.modelData.current && !row.modelData.unloaded
                                    onClicked: Resources.unloadTab(row.modelData.tabIndex)
                                    QQC2.ToolTip.text: text
                                    QQC2.ToolTip.visible: hovered
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                }
                            }
                        }
                    }
                }

                // --- Схема ---
                ResourceChart {
                    indicator: indicator
                    tabsModel: tabsModel
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
            }

            GridLayout {
                Layout.fillWidth: true
                columns: 2
                columnSpacing: Kirigami.Units.largeSpacing

                QQC2.Label {
                    Layout.alignment: Qt.AlignRight
                    text: i18nc("@label:slider", "Предел памяти:")
                }
                RowLayout {
                    Layout.fillWidth: true
                    QQC2.Slider {
                        id: memorySlider
                        Layout.fillWidth: true
                        from: 10
                        to: 80
                        stepSize: 5
                        value: Resources.memoryBudgetPercent
                        onMoved: Resources.memoryBudgetPercent = value
                    }
                    QQC2.Label {
                        text: i18nc("@info %1 percent of RAM", "%1 % ОЗУ", memorySlider.value)
                    }
                }
                QQC2.Label {
                    Layout.alignment: Qt.AlignRight
                    text: i18nc("@label:spinbox", "Ядер процессора:")
                }
                QQC2.SpinBox {
                    from: 1
                    to: 8
                    value: Resources.cpuCores
                    onValueModified: Resources.cpuCores = value
                }
            }
        }
    }
}
