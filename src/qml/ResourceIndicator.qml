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
import QtCore
import org.kde.kirigamiaddons.delegates as Delegates
import org.armbrowser

QQC2.ToolButton {
    id: indicator

    required property TabModel tabs
    // Окно браузера: для кнопки «Настроить…» (раздел «Производительность»).
    required property var appWindow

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
              + (Resources.systemMemoryLow ? "\n" + i18nc("@info:tooltip", "Системе не хватает памяти: фоновые вкладки замораживаются через 30 секунд простоя.") : "")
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

    // Выбранный вид панели запоминается между запусками.
    Settings {
        id: viewSettings
        category: "ResourceIndicator"
        property int view: 0 // 0 — список, 1 — схема
    }

    // Панель подробностей по HIG KDE: заголовок с переключателем вида и
    // кнопкой «Настроить…» (настройки — в окне настроек, не здесь); сначала
    // главное, технические подробности свёрнуты в «Подробнее».
    QQC2.Popup {
        id: details
        onAboutToShow: indicator.syncTabs()
        y: indicator.height
        x: indicator.width - width
        width: Kirigami.Units.gridUnit * 26
        padding: Kirigami.Units.largeSpacing
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.largeSpacing

            // --- Заголовок ---
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 2
                    text: i18nc("@title", "Ресурсы браузера")
                    elide: Text.ElideRight
                }
                QQC2.ToolButton {
                    icon.name: "view-list-details"
                    text: i18nc("@action:button view mode", "Список")
                    display: QQC2.AbstractButton.IconOnly
                    checkable: true
                    checked: viewSettings.view === 0
                    onClicked: viewSettings.view = 0
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
                QQC2.ToolButton {
                    icon.name: "office-chart-bar"
                    text: i18nc("@action:button view mode", "Схема")
                    display: QQC2.AbstractButton.IconOnly
                    checkable: true
                    checked: viewSettings.view === 1
                    onClicked: viewSettings.view = 1
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
                Kirigami.Separator {
                    Layout.fillHeight: true
                    Layout.topMargin: Kirigami.Units.smallSpacing
                    Layout.bottomMargin: Kirigami.Units.smallSpacing
                }
                QQC2.ToolButton {
                    icon.name: "configure"
                    text: i18nc("@action:button", "Настроить…")
                    display: QQC2.AbstractButton.IconOnly
                    onClicked: {
                        details.close();
                        indicator.appWindow.showSettings("performance");
                    }
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
            }

            // --- Сообщения о состоянии: значок + текст, не только цвет ---
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: Resources.level !== Resources.Normal || Resources.systemMemoryLow
                type: Resources.level === Resources.Critical ? Kirigami.MessageType.Error : Kirigami.MessageType.Warning
                text: Resources.level === Resources.Critical
                      ? i18nc("@info", "Браузер почти исчерпал свой предел. Давно не открывавшиеся вкладки выгружаются.")
                      : Resources.systemMemoryLow
                        ? i18nc("@info %1 size", "Системе не хватает памяти: свободно %1, и программы уже ждут её. Фоновые вкладки замораживаются через 30 секунд простоя.", indicator.formatBytes(Resources.systemAvailable))
                        : i18nc("@info", "Браузер близок к своему пределу: фоновые вкладки замораживаются быстрее.")
            }
            Kirigami.InlineMessage {
                Layout.fillWidth: true
                visible: !Resources.cgroupsActive
                type: Kirigami.MessageType.Information
                text: i18nc("@info", "Ограничения системы недоступны (%1). Браузер всё равно следит за бюджетом и замораживает фоновые вкладки, но не может ограничить их процессор.", Resources.cgroupsError)
            }

            StackLayout {
                Layout.fillWidth: true
                currentIndex: viewSettings.view

                // --- Список ---
                ColumnLayout {
                    spacing: Kirigami.Units.largeSpacing

                    // Обычная сетка, а не Kirigami.FormLayout: тот при длинном
                    // значении сам переходит в «узкий» режим и панель перекашивало.
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 2
                        columnSpacing: Kirigami.Units.largeSpacing
                        rowSpacing: Kirigami.Units.smallSpacing

                        InfoCaption { text: i18nc("@label", "Память:") }
                        InfoValue { text: i18nc("@info %1 used %2 cap", "%1 из %2", indicator.formatBytes(Resources.memoryUsed), indicator.formatBytes(Resources.memoryCap)) }

                        InfoCaption { text: i18nc("@label", "Процессор:") }
                        InfoValue { text: i18nc("@info", "%1 из %2 ядер", indicator.formatCores(Resources.cpuCoresUsed), Resources.cpuCores) }

                        InfoCaption { text: i18nc("@label", "Свободно в системе:") }
                        InfoValue { text: indicator.formatBytes(Resources.systemAvailable) }
                    }

                    // Подробности для тех, кому нужно (HIG: просто по умолчанию).
                    QQC2.ToolButton {
                        id: moreButton
                        checkable: true
                        icon.name: checked ? "arrow-down" : "arrow-right"
                        text: i18nc("@action:button", "Подробнее")
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.gridUnit
                        visible: moreButton.checked
                        columns: 2
                        columnSpacing: Kirigami.Units.largeSpacing
                        rowSpacing: Kirigami.Units.smallSpacing

                        InfoCaption { text: i18nc("@label", "Страницы:") }
                        InfoValue { text: indicator.formatBytes(Resources.pagesMemory) }

                        InfoCaption { text: i18nc("@label", "Интерфейс и сеть:") }
                        InfoValue { text: indicator.formatBytes(Resources.uiMemory) }

                        InfoCaption { text: i18nc("@label", "Видеопамять:") }
                        InfoValue { text: indicator.formatBytes(Resources.gpuMemory) }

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

                    Kirigami.Heading {
                        level: 3
                        text: i18nc("@title", "Вкладки")
                    }

                    ListView {
                        id: tabList
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(contentHeight, Kirigami.Units.gridUnit * 14)
                        clip: true
                        // Модель обновляется на месте (syncTabs): прокрутка
                        // остаётся там, где её оставили.
                        model: tabsModel
                        QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

                        delegate: Delegates.RoundedItemDelegate {
                            id: row
                            required property var model
                            required property int index
                            width: ListView.view ? ListView.view.width : 0
                            text: row.model.title
                            icon.name: row.model.unloaded ? "media-eject"
                                     : row.model.frozen ? "media-playback-pause"
                                     : row.model.playingAudio ? "audio-volume-high"
                                     : "internet-web-browser"
                            highlighted: row.model.current
                            onClicked: indicator.tabs.currentIndex = row.model.tabIndex

                            contentItem: RowLayout {
                                spacing: Kirigami.Units.smallSpacing
                                Delegates.SubtitleContentItem {
                                    Layout.fillWidth: true
                                    itemDelegate: row
                                    subtitle: row.model.unloaded ? i18nc("@info:status", "Выгружена")
                                        : !indicator ? ""
                                        : row.model.frozen ? i18nc("@info:status %1 memory", "Заморожена · %1", indicator.formatBytes(row.model.memory))
                                        : row.model.memory > 0 ? i18nc("@info:status %1 memory %2 cores", "%1 · %2 ядра", indicator.formatBytes(row.model.memory), indicator.formatCores(row.model.cpu))
                                        : i18nc("@info:status", "Работает")
                                }
                                QQC2.ToolButton {
                                    icon.name: "media-playback-pause"
                                    text: i18nc("@action:button", "Заморозить")
                                    display: QQC2.AbstractButton.IconOnly
                                    visible: !row.model.current && !row.model.unloaded && !row.model.frozen
                                    onClicked: Resources.freezeTab(row.model.tabIndex)
                                    QQC2.ToolTip.text: text
                                    QQC2.ToolTip.visible: hovered
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                }
                                QQC2.ToolButton {
                                    icon.name: "media-eject"
                                    text: i18nc("@action:button", "Выгрузить")
                                    display: QQC2.AbstractButton.IconOnly
                                    visible: !row.model.current && !row.model.unloaded
                                    onClicked: Resources.unloadTab(row.model.tabIndex)
                                    QQC2.ToolTip.text: text
                                    QQC2.ToolTip.visible: hovered
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                }
                            }
                        }

                        Kirigami.PlaceholderMessage {
                            anchors.centerIn: parent
                            width: parent.width - Kirigami.Units.gridUnit * 2
                            visible: tabList.count === 0
                            text: i18nc("@info:placeholder", "Нет открытых вкладок")
                        }
                    }
                }

                // --- Схема ---
                ResourceChart {
                    indicator: indicator
                    tabsModel: tabsModel
                }
            }
        }
    }
}
