// SPDX-License-Identifier: GPL-3.0-or-later
//
// Настройки браузера. По HIG изменения применяются сразу, без кнопки
// «Применить». Разделы — на вкладках, каждая оформлена как
// Kirigami.FormLayout.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

Kirigami.Dialog {
    id: dialog

    // Каким окно запущено сейчас (вкладки в заголовке или нет).
    property bool appWindowFrameless: false

    title: i18nc("@title:window", "Настройки")
    standardButtons: Kirigami.Dialog.Close
    preferredWidth: Kirigami.Units.gridUnit * 34
    padding: Kirigami.Units.largeSpacing

    // Браузер по умолчанию могли сменить в «Параметрах системы».
    onOpened: AppSettings.refreshDefaultBrowser()

    readonly property var searchEngines: [
        { name: "Google", url: "https://www.google.com/search?q=%s" },
        { name: i18nc("@item:inlistbox search engine", "Яндекс"), url: "https://yandex.ru/search/?text=%s" },
        { name: "Perplexity", url: "https://www.perplexity.ai/search?q=%s" },
        { name: "DuckDuckGo", url: "https://duckduckgo.com/?q=%s" },
        { name: "Bing", url: "https://www.bing.com/search?q=%s" },
        { name: "Startpage", url: "https://www.startpage.com/do/search?q=%s" },
    ]

    function formatDate(date) {
        return date && !isNaN(date.getTime())
            ? date.toLocaleString(Qt.locale(), Locale.ShortFormat)
            : i18nc("@info never updated", "никогда");
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        QQC2.TabBar {
            id: tabBar
            Layout.fillWidth: true
            QQC2.TabButton { text: i18nc("@title:tab", "Общие") }
            QQC2.TabButton { text: i18nc("@title:tab", "Сеть") }
            QQC2.TabButton { text: i18nc("@title:tab", "Производительность") }
            QQC2.TabButton { text: i18nc("@title:tab", "Реклама") }
            QQC2.TabButton { text: i18nc("@title:tab", "Сайты") }
        }

        StackLayout {
            Layout.fillWidth: true
            currentIndex: tabBar.currentIndex

            // --- Общие ---
            Kirigami.FormLayout {
                Kirigami.Separator {
                    Kirigami.FormData.isSection: true
                    Kirigami.FormData.label: i18nc("@title:group", "Окно")
                }
                QQC2.CheckBox {
                    Kirigami.FormData.label: i18nc("@label", "Вид:")
                    text: i18nc("@option:check", "Вкладки в заголовке окна")
                    checked: AppSettings.tabsInTitleBar
                    onToggled: AppSettings.tabsInTitleBar = checked
                }
                QQC2.Label {
                    visible: AppSettings.tabsInTitleBar !== appWindowFrameless
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 18
                    wrapMode: Text.Wrap
                    font: Kirigami.Theme.smallFont
                    text: i18nc("@info", "Изменение вступит в силу после перезапуска браузера.")
                }
                QQC2.CheckBox {
                    text: i18nc("@option:check", "Показывать панель закладок (Ctrl+Shift+B)")
                    checked: AppSettings.showBookmarksBar
                    onToggled: AppSettings.showBookmarksBar = checked
                }

                Kirigami.Separator {
                    Kirigami.FormData.isSection: true
                    Kirigami.FormData.label: i18nc("@title:group", "Поиск")
                }
                QQC2.ComboBox {
                    Kirigami.FormData.label: i18nc("@label:listbox", "Поисковая система:")
                    model: dialog.searchEngines
                    textRole: "name"
                    valueRole: "url"
                    Component.onCompleted: currentIndex = Math.max(0, indexOfValue(UrlUtils.searchTemplate))
                    onActivated: UrlUtils.searchTemplate = currentValue
                }

                Kirigami.Separator {
                    Kirigami.FormData.isSection: true
                    Kirigami.FormData.label: i18nc("@title:group", "Браузер по умолчанию")
                }
                QQC2.Label {
                    Kirigami.FormData.label: i18nc("@label", "Сейчас:")
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 18
                    wrapMode: Text.Wrap
                    text: AppSettings.defaultBrowser
                        ? i18nc("@info", "ARM Browser — браузер по умолчанию. Ссылки из других программ открываются здесь, новой вкладкой.")
                        : i18nc("@info", "Ссылки из других программ открывает другой браузер.")
                }
                QQC2.Button {
                    visible: !AppSettings.defaultBrowser
                    icon.name: "internet-web-browser"
                    text: i18nc("@action:button", "Сделать браузером по умолчанию")
                    onClicked: AppSettings.makeDefaultBrowser()
                }
            }

            // --- Сеть ---
            Kirigami.FormLayout {
                QQC2.ComboBox {
                    Kirigami.FormData.label: i18nc("@label:listbox", "Представляться как:")
                    model: [
                        i18nc("@item:inlistbox browser", "Safari (рекомендуется: тот же движок)"),
                        "Google Chrome",
                        "Mozilla Firefox",
                        i18nc("@item:inlistbox browser", "Яндекс Браузер"),
                        "Opera",
                        i18nc("@item:inlistbox", "Своя строка"),
                    ]
                    currentIndex: NetworkSettings.identity
                    onActivated: index => NetworkSettings.identity = index
                }
                QQC2.TextField {
                    Kirigami.FormData.label: i18nc("@label:textbox", "User-Agent:")
                    visible: NetworkSettings.identity === NetworkSettings.CustomIdentity
                    Layout.fillWidth: true
                    text: NetworkSettings.customUserAgent
                    onEditingFinished: NetworkSettings.customUserAgent = text
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 18
                    wrapMode: Text.Wrap
                    font: Kirigami.Theme.smallFont
                    text: i18nc("@info", "Некоторые сервисы работают только с определёнными браузерами. Изменение действует на страницы после их перезагрузки.")
                }
                QQC2.ComboBox {
                    Kirigami.FormData.label: i18nc("@label:listbox", "Прокси:")
                    model: [
                        i18nc("@item:inlistbox", "Системный прокси KDE"),
                        i18nc("@item:inlistbox", "Без прокси"),
                        i18nc("@item:inlistbox", "Указать вручную"),
                    ]
                    currentIndex: NetworkSettings.mode
                    onActivated: index => NetworkSettings.mode = index
                }
                QQC2.TextField {
                    Kirigami.FormData.label: i18nc("@label:textbox", "Адрес прокси:")
                    visible: NetworkSettings.mode === NetworkSettings.Custom
                    placeholderText: "socks5://127.0.0.1:10808"
                    text: NetworkSettings.customProxy
                    onEditingFinished: NetworkSettings.customProxy = text
                }
                QQC2.Label {
                    Kirigami.FormData.label: i18nc("@label", "Сейчас:")
                    text: NetworkSettings.effectiveProxy || i18nc("@info", "напрямую")
                }
                QQC2.TextArea {
                    Kirigami.FormData.label: i18nc("@label:textbox", "Сайты без прокси:")
                    Layout.fillWidth: true
                    Layout.preferredHeight: Kirigami.Units.gridUnit * 4
                    placeholderText: "ozon.ru"
                    text: NetworkSettings.directHosts.join("\n")
                    onEditingFinished: NetworkSettings.directHosts = text.split("\n")
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 18
                    wrapMode: Text.Wrap
                    font: Kirigami.Theme.smallFont
                    text: i18nc("@info", "Сайты из этого списка открываются напрямую, мимо VPN, вместе с поддоменами. Это нужно магазинам и банкам, которые не пускают с адресов VPN.")
                }
            }

            // --- Производительность ---
            Kirigami.FormLayout {
                RowLayout {
                    Kirigami.FormData.label: i18nc("@label:slider", "Предел памяти:")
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
                        text: i18nc("@info %1 percent of RAM %2 size", "%1 % ОЗУ (%2)", memorySlider.value,
                                    Qt.locale().formattedDataSize(Resources.memoryCap, 1, Locale.DataSizeTraditionalFormat))
                    }
                }
                QQC2.SpinBox {
                    Kirigami.FormData.label: i18nc("@label:spinbox", "Ядер процессора:")
                    from: 1
                    to: 8
                    value: Resources.cpuCores
                    onValueModified: Resources.cpuCores = value
                }
                QQC2.SpinBox {
                    Kirigami.FormData.label: i18nc("@label:spinbox", "Замораживать фоновые вкладки через:")
                    from: 1
                    to: 240
                    value: Resources.freezeAfterMinutes
                    textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 is minutes", "%1 мин", v)
                    valueFromText: (text, locale) => parseInt(text)
                    onValueModified: Resources.freezeAfterMinutes = value
                }
                QQC2.SpinBox {
                    Kirigami.FormData.label: i18nc("@label:spinbox", "Выгружать фоновые вкладки через:")
                    from: 2
                    to: 1440
                    stepSize: 5
                    value: Resources.unloadAfterMinutes
                    textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 is minutes", "%1 мин", v)
                    valueFromText: (text, locale) => parseInt(text)
                    onValueModified: Resources.unloadAfterMinutes = value
                }
                QQC2.Label {
                    Layout.fillWidth: true
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 18
                    wrapMode: Text.Wrap
                    font: Kirigami.Theme.smallFont
                    text: i18nc("@info", "Замороженная вкладка не тратит процессор, но держит память. Выгруженная освобождает память и загружается заново, когда её открывают. Вкладки со звуком, камерой или микрофоном не замораживаются, как и сайты с отметкой «Не усыплять этот сайт» в меню.")
                }
            }

            // --- Блокировка рекламы ---
            ColumnLayout {
                spacing: Kirigami.Units.largeSpacing
                Kirigami.FormLayout {
                    Layout.fillWidth: true
                    QQC2.Switch {
                        Kirigami.FormData.label: i18nc("@label", "Блокировать рекламу:")
                        checked: AdBlock.enabled
                        onToggled: AdBlock.enabled = checked
                    }
                    QQC2.Label {
                        Kirigami.FormData.label: i18nc("@label", "Состояние:")
                        Layout.fillWidth: true
                        Layout.maximumWidth: Kirigami.Units.gridUnit * 18
                        wrapMode: Text.Wrap
                        text: {
                            switch (AdBlock.status) {
                            case AdBlock.Downloading:
                                return i18nc("@info:status", "Загрузка списков…");
                            case AdBlock.Compiling:
                                return i18nc("@info:status", "Подготовка правил…");
                            case AdBlock.Error:
                                return AdBlock.errorString;
                            case AdBlock.Ready:
                                return i18nc("@info:status %1 rules %2 date", "%1 правил, обновлено %2",
                                             AdBlock.ruleCount.toLocaleString(Qt.locale(), "f", 0), dialog.formatDate(AdBlock.lastUpdate));
                            default:
                                return i18nc("@info:status", "Не запущена");
                            }
                        }
                    }
                    QQC2.Button {
                        icon.name: "view-refresh"
                        text: i18nc("@action:button", "Обновить списки")
                        enabled: AdBlock.enabled && AdBlock.status !== AdBlock.Downloading && AdBlock.status !== AdBlock.Compiling
                        onClicked: AdBlock.updateNow()
                    }
                    QQC2.TextArea {
                        id: sourcesField
                        Kirigami.FormData.label: i18nc("@label:textbox", "Списки фильтров:")
                        Layout.fillWidth: true
                        Layout.preferredHeight: Kirigami.Units.gridUnit * 4
                        wrapMode: TextEdit.NoWrap
                        font.family: "monospace"
                        text: AdBlock.sources.join("\n")
                        onEditingFinished: {
                            const list = text.split("\n").map(s => s.trim()).filter(s => s.length > 0);
                            if (list.length > 0)
                                AdBlock.sources = list;
                        }
                    }
                }

                // Сайты, на которых блокировка отключена.
                Kirigami.Heading {
                    level: 5
                    visible: AdBlock.allowedSites.length > 0
                    text: i18nc("@title", "Сайты без блокировки рекламы")
                }
                Repeater {
                    model: AdBlock.allowedSites
                    delegate: RowLayout {
                        required property string modelData
                        Layout.fillWidth: true
                        QQC2.Label {
                            Layout.fillWidth: true
                            text: modelData
                            elide: Text.ElideRight
                        }
                        QQC2.ToolButton {
                            icon.name: "list-remove"
                            text: i18nc("@action:button", "Блокировать снова")
                            display: QQC2.AbstractButton.IconOnly
                            onClicked: AdBlock.setSiteAllowed("https://" + modelData + "/", false)
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        }
                    }
                }
            }

            // --- Сайты ---
            ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                QQC2.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: i18nc("@info", "Сайты с особыми настройками: доступ к камере и микрофону, автовоспроизведение, «Не усыплять». Меняются через меню браузера на открытом сайте.")
                }
                Kirigami.PlaceholderMessage {
                    Layout.fillWidth: true
                    Layout.topMargin: Kirigami.Units.gridUnit
                    visible: SitePermissions.entries.length === 0
                    icon.name: "preferences-web-browser-cookies"
                    text: i18nc("@info:placeholder", "Особых настроек сайтов нет")
                }
                // Запомненные решения о камере, микрофоне, экране и прочем.
                Repeater {
                    model: SitePermissions.entries
                    delegate: RowLayout {
                        id: permissionRow
                        required property var modelData
                        Layout.fillWidth: true

                        function describe(value) {
                            return value === 1 ? i18nc("@info permission", "разрешено")
                                 : value === 0 ? i18nc("@info permission", "запрещено")
                                 : "";
                        }
                        function summary() {
                            const parts = [];
                            const d = permissionRow.modelData;
                            if (d.camera >= 0)
                                parts.push(i18nc("@info %1 state", "камера: %1", describe(d.camera)));
                            if (d.microphone >= 0)
                                parts.push(i18nc("@info %1 state", "микрофон: %1", describe(d.microphone)));
                            if (d.display >= 0)
                                parts.push(i18nc("@info %1 state", "экран: %1", describe(d.display)));
                            if (d.autoplay === SitePermissions.AutoplayAllow)
                                parts.push(i18nc("@info", "автовоспроизведение: со звуком"));
                            else if (d.autoplay === SitePermissions.AutoplayDeny)
                                parts.push(i18nc("@info", "автовоспроизведение: запрещено"));
                            if (d.keepActive)
                                parts.push(i18nc("@info", "не усыплять"));
                            return parts.join(", ");
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: permissionRow.modelData.site.replace(/^https?:\/\//, "")
                                elide: Text.ElideRight
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: permissionRow.summary()
                                font: Kirigami.Theme.smallFont
                                opacity: 0.7
                                elide: Text.ElideRight
                            }
                        }
                        QQC2.ToolButton {
                            icon.name: "edit-delete-remove"
                            text: i18nc("@action:button", "Забыть решение")
                            display: QQC2.AbstractButton.IconOnly
                            onClicked: SitePermissions.forget(permissionRow.modelData.site)
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        }
                    }
                }
            }
        }
    }
}
