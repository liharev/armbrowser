// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.armbrowser

QQC2.ToolBar {
    id: bar

    required property TabModel tabs
    required property var appWindow
    readonly property ArmWebView view: tabs.currentView

    function showResources() {
        resourceIndicator.clicked();
    }

    function showDownloads() {
        downloadsButton.openList();
    }

    function focusAddress() {
        address.forceActiveFocus(Qt.ShortcutFocusReason);
        address.selectAll();
    }

    contentItem: RowLayout {
        spacing: Kirigami.Units.mediumSpacing

        // Назад/вперёд — логически парные действия, поэтому стоят вплотную.
        RowLayout {
            spacing: 0
            QQC2.ToolButton {
                icon.name: "go-previous"
                text: i18nc("@action:button", "Назад")
                display: QQC2.AbstractButton.IconOnly
                enabled: bar.view && bar.view.canGoBack
                onClicked: bar.view.goBack()
                QQC2.ToolTip.text: text + " (Alt+←)"
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            QQC2.ToolButton {
                icon.name: "go-next"
                text: i18nc("@action:button", "Вперёд")
                display: QQC2.AbstractButton.IconOnly
                enabled: bar.view && bar.view.canGoForward
                onClicked: bar.view.goForward()
                QQC2.ToolTip.text: text + " (Alt+→)"
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
            }
        }

        QQC2.ToolButton {
            readonly property bool loading: bar.view && bar.view.loading
            icon.name: loading ? "process-stop" : "view-refresh"
            text: loading ? i18nc("@action:button", "Остановить") : i18nc("@action:button", "Обновить")
            display: QQC2.AbstractButton.IconOnly
            enabled: bar.view !== null
            onClicked: loading ? bar.view.stop() : bar.view.reload()
            QQC2.ToolTip.text: loading ? text + " (Esc)" : text + " (F5)"
            QQC2.ToolTip.visible: hovered
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
        }

        QQC2.TextField {
            id: address
            Layout.fillWidth: true
            placeholderText: i18nc("@info:placeholder", "Введите адрес или запрос для поиска")
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
            selectByMouse: true

            readonly property url currentUrl: bar.view ? bar.view.url : ""
            function showCurrent() {
                const u = currentUrl.toString();
                text = (u === "about:blank") ? "" : (activeFocus ? u : UrlUtils.displayString(currentUrl));
            }
            onCurrentUrlChanged: if (!activeFocus) showCurrent()
            onActiveFocusChanged: {
                if (activeFocus) {
                    const u = currentUrl.toString();
                    text = u === "about:blank" ? "" : u;
                    selectAll();
                } else {
                    showCurrent();
                }
            }
            Component.onCompleted: showCurrent()

            function go(target) {
                completion.close();
                if (target.toString() === "")
                    return;
                if (bar.view)
                    bar.view.url = target;
                else
                    bar.appWindow.requestTab(target, false, bar.tabs.currentIndex);
                bar.view && bar.view.forceActiveFocus();
            }

            onAccepted: {
                if (completion.visible && suggestionList.currentIndex >= 0)
                    go(completion.suggestions[suggestionList.currentIndex].url);
                else
                    go(UrlUtils.fromAddressBarInput(text));
            }
            onTextEdited: {
                completion.suggestions = History.suggestions(text, 8);
                suggestionList.currentIndex = -1;
                if (completion.suggestions.length > 0 && text.length > 0)
                    completion.open();
                else
                    completion.close();
            }
            Keys.onEscapePressed: {
                if (completion.visible) {
                    completion.close();
                    return;
                }
                showCurrent();
                bar.view && bar.view.forceActiveFocus();
            }
            Keys.onDownPressed: if (completion.visible) suggestionList.incrementCurrentIndex()
            Keys.onUpPressed: if (completion.visible) suggestionList.decrementCurrentIndex()

            // Сайт открыт, несмотря на ошибку сертификата: знак слева в поле
            // адреса, как «Не защищено» в других браузерах.
            leftPadding: insecureButton.visible ? insecureButton.width + Kirigami.Units.smallSpacing : undefined
            QQC2.ToolButton {
                id: insecureButton
                visible: bar.view !== null && bar.view.insecure
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                height: parent.height - 2
                width: height
                flat: true
                focusPolicy: Qt.NoFocus
                icon.name: "security-low"
                text: i18nc("@info:tooltip", "Соединение не защищено: сертификат сайта не прошёл проверку")
                display: QQC2.AbstractButton.IconOnly
                QQC2.ToolTip.text: text
                QQC2.ToolTip.visible: hovered || pressed
                QQC2.ToolTip.delay: pressed ? 0 : Kirigami.Units.toolTipDelay
            }

            // Закладка текущей страницы — внутри поля адреса, справа.
            rightPadding: bookmarkButton.width + Kirigami.Units.smallSpacing
            QQC2.ToolButton {
                id: bookmarkButton
                readonly property bool bookmarked: {
                    Bookmarks.revision;
                    return bar.view !== null && Bookmarks.isBookmarked(bar.view.url);
                }
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                height: parent.height - 2
                width: height
                visible: bar.view !== null && address.currentUrl.toString().startsWith("http")
                icon.name: bookmarked ? "bookmarks-bookmarked" : "bookmarks"
                icon.color: bookmarked ? Kirigami.Theme.highlightColor : Kirigami.Theme.textColor
                text: bookmarked ? i18nc("@action:button", "Удалить закладку") : i18nc("@action:button", "Добавить в закладки")
                display: QQC2.AbstractButton.IconOnly
                flat: true
                onClicked: Bookmarks.toggle(bar.view.url, bar.view.title)
                QQC2.ToolTip.text: text + " (Ctrl+D)"
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
            }

            // Подсказки из закладок и истории.
            QQC2.Popup {
                id: completion
                property var suggestions: []
                y: address.height
                width: address.width
                padding: 0
                focus: false
                closePolicy: QQC2.Popup.CloseOnPressOutsideParent

                contentItem: ListView {
                    id: suggestionList
                    implicitHeight: contentHeight
                    model: completion.suggestions
                    currentIndex: -1
                    keyNavigationEnabled: false
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        required property int index
                        width: ListView.view.width
                        highlighted: ListView.isCurrentItem
                        icon.name: modelData.bookmark ? "bookmarks" : "view-history"
                        text: modelData.title ? modelData.title + "  —  " + UrlUtils.displayString(modelData.url)
                                              : UrlUtils.displayString(modelData.url)
                        onClicked: address.go(modelData.url)
                    }
                }
            }

            // Полоса загрузки по нижнему краю поля адреса.
            Rectangle {
                anchors.left: parent.left
                anchors.bottom: parent.bottom
                anchors.margins: 1
                height: Math.round(Kirigami.Units.smallSpacing / 2)
                width: (parent.width - 2) * (bar.view ? bar.view.loadProgress / 100 : 0)
                visible: bar.view && bar.view.loading
                color: Kirigami.Theme.highlightColor
                radius: height / 2
            }
        }

        DownloadsButton {
            id: downloadsButton
        }

        // Загрузка ресурсов, выделенных браузеру: всегда на виду, рядом с меню.
        ResourceIndicator {
            id: resourceIndicator
            tabs: bar.tabs
            appWindow: bar.appWindow
        }

        QQC2.ToolButton {
            id: menuButton
            icon.name: "application-menu"
            text: i18nc("@action:button", "Меню")
            display: QQC2.AbstractButton.IconOnly
            down: appMenu.visible
            onPressed: appMenu.opened ? appMenu.close() : appMenu.popup(menuButton, 0, menuButton.height)
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered && !appMenu.visible
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

            QQC2.Menu {
                id: appMenu
                onAboutToShow: zoomSpin.sync()
                QQC2.MenuItem {
                    icon.name: "tab-new"
                    text: i18nc("@action:inmenu", "Новая вкладка")
                    onTriggered: bar.appWindow.newTab()
                }
                QQC2.MenuSeparator {}
                QQC2.MenuItem {
                    id: adblockItem
                    // Список исключений меняется — пересчитываем отметку.
                    readonly property bool siteAllowed: {
                        AdBlock.allowedSites;
                        return bar.view !== null && AdBlock.isSiteAllowed(bar.view.url);
                    }
                    readonly property bool webPage: bar.view !== null
                        && (bar.view.url.toString().startsWith("http:") || bar.view.url.toString().startsWith("https:"))
                    icon.name: "security-high"
                    text: i18nc("@action:inmenu", "Блокировать рекламу на этом сайте")
                    checkable: true
                    checked: AdBlock.enabled && !siteAllowed
                    enabled: AdBlock.enabled && webPage
                    onTriggered: {
                        AdBlock.setSiteAllowed(bar.view.url, !checked);
                        // Переключение разрывает привязку checked — восстанавливаем.
                        checked = Qt.binding(() => AdBlock.enabled && !siteAllowed);
                        bar.view.reload();
                    }
                }
                QQC2.MenuItem {
                    // Магазины и банки, которые не пускают через VPN.
                    readonly property string host: bar.view ? bar.view.url.toString().replace(/^https?:\/\/(www\.)?/, "").split(/[\/:?#]/)[0] : ""
                    readonly property bool direct: NetworkSettings.directHosts.some(h => host === h || host.endsWith("." + h))
                    icon.name: "network-vpn"
                    text: i18nc("@action:inmenu", "Открывать этот сайт без VPN")
                    checkable: true
                    checked: direct
                    visible: NetworkSettings.effectiveProxy !== ""
                    height: visible ? implicitHeight : 0
                    enabled: host !== "" && adblockItem.webPage
                    onTriggered: {
                        if (direct)
                            NetworkSettings.directHosts = NetworkSettings.directHosts.filter(h => !(host === h || host.endsWith("." + h)));
                        else
                            NetworkSettings.addDirectHost(host);
                        checked = Qt.binding(() => direct);
                        bar.view.reload();
                    }
                }
                // Автовоспроизведение видео и звука — отдельно для каждого сайта.
                QQC2.Menu {
                    id: autoplayMenu
                    title: i18nc("@title:menu", "Автовоспроизведение на этом сайте")
                    icon.name: "media-playback-start"
                    enabled: adblockItem.webPage
                    // Меняется при выборе — пересчитываем отметки.
                    readonly property int policy: {
                        SitePermissions.entries;
                        return bar.view ? SitePermissions.autoplay(bar.view.url) : SitePermissions.AutoplayWithoutSound;
                    }
                    function choose(value) {
                        SitePermissions.setAutoplay(bar.view.url, value);
                        bar.view.reload(); // правило применяется при загрузке страницы
                    }
                    QQC2.MenuItem {
                        text: i18nc("@action:inmenu autoplay", "Разрешить со звуком")
                        checkable: true
                        checked: autoplayMenu.policy === SitePermissions.AutoplayAllow
                        onTriggered: autoplayMenu.choose(SitePermissions.AutoplayAllow)
                    }
                    QQC2.MenuItem {
                        text: i18nc("@action:inmenu autoplay", "Только без звука (по умолчанию)")
                        checkable: true
                        checked: autoplayMenu.policy === SitePermissions.AutoplayWithoutSound
                        onTriggered: autoplayMenu.choose(SitePermissions.AutoplayWithoutSound)
                    }
                    QQC2.MenuItem {
                        text: i18nc("@action:inmenu autoplay", "Запретить")
                        checkable: true
                        checked: autoplayMenu.policy === SitePermissions.AutoplayDeny
                        onTriggered: autoplayMenu.choose(SitePermissions.AutoplayDeny)
                    }
                }
                // Вкладки сайта не замораживаются и не выгружаются в фоне.
                QQC2.MenuItem {
                    icon.name: "system-suspend-inhibited"
                    text: i18nc("@action:inmenu", "Не усыплять этот сайт")
                    enabled: adblockItem.webPage
                    checkable: true
                    checked: {
                        SitePermissions.entries;
                        return bar.view ? SitePermissions.keepActive(bar.view.url) : false;
                    }
                    onTriggered: SitePermissions.setKeepActive(bar.view.url, checked)
                }
                QQC2.MenuItem {
                    icon.name: "folder-download"
                    text: i18nc("@action:inmenu", "Загрузки")
                    onTriggered: bar.showDownloads()
                }
                QQC2.MenuItem {
                    icon.name: "bookmarks"
                    text: i18nc("@action:inmenu", "Закладки")
                    onTriggered: bar.appWindow.showLibrary(0)
                }
                QQC2.MenuItem {
                    icon.name: "bookmarks-bookmarked"
                    text: i18nc("@action:inmenu", "Панель закладок")
                    checkable: true
                    checked: AppSettings.showBookmarksBar
                    onTriggered: {
                        AppSettings.showBookmarksBar = !AppSettings.showBookmarksBar;
                        checked = Qt.binding(() => AppSettings.showBookmarksBar);
                    }
                }
                QQC2.MenuItem {
                    icon.name: "view-history"
                    text: i18nc("@action:inmenu", "История")
                    onTriggered: bar.appWindow.showLibrary(1)
                }
                QQC2.MenuSeparator {}
                // Масштаб — в единицах KDE: исходный равен масштабу экрана в
                // «Параметрах системы» (например, 125 %).
                QQC2.MenuItem {
                    action: bar.appWindow.zoomInAction
                }
                QQC2.MenuItem {
                    action: bar.appWindow.zoomOutAction
                }
                // Текущий масштаб: ввод с клавиатуры или стрелками.
                RowLayout {
                    width: ListView.view ? ListView.view.width : implicitWidth
                    spacing: Kirigami.Units.smallSpacing
                    QQC2.Label {
                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.largeSpacing + Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing
                        text: i18nc("@label:spinbox", "Текущий масштаб")
                    }
                    QQC2.SpinBox {
                        id: zoomSpin
                        Layout.rightMargin: Kirigami.Units.smallSpacing
                        enabled: bar.view !== null
                        editable: true
                        from: 50
                        to: 500
                        stepSize: 10
                        textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 is percent", "%1 %", v)
                        valueFromText: (text, locale) => parseInt(text)
                        function sync() {
                            value = bar.appWindow.zoomPercent(bar.view);
                        }
                        onValueModified: bar.appWindow.setZoomPercent(bar.view, value)
                        Connections {
                            target: bar.view
                            ignoreUnknownSignals: true
                            function onZoomFactorChanged() { zoomSpin.sync(); }
                        }
                    }
                }
                QQC2.MenuItem {
                    action: bar.appWindow.zoomResetAction
                }
                QQC2.MenuSeparator {}
                QQC2.MenuItem {
                    icon.name: "edit-clear-history"
                    text: i18nc("@action:inmenu", "Удалить данные сайта…")
                    enabled: bar.view !== null && bar.view.url.toString() !== "" && bar.view.siteName() !== ""
                    onTriggered: clearSiteDialog.open()
                }
                QQC2.MenuItem {
                    icon.name: "document-print"
                    text: i18nc("@action:inmenu", "Печать…")
                    enabled: bar.view !== null && Printing.available
                    onTriggered: bar.appWindow.printCurrentPage()
                }
                QQC2.MenuItem {
                    icon.name: "view-fullscreen"
                    text: i18nc("@action:inmenu", "Полноэкранный режим")
                    checkable: true
                    checked: bar.appWindow.chromeHidden
                    onTriggered: bar.appWindow.toggleFullscreen()
                }
                QQC2.MenuSeparator {}
                QQC2.MenuItem {
                    icon.name: "configure"
                    text: i18nc("@action:inmenu", "Настроить ARM Browser…")
                    onTriggered: bar.appWindow.showSettings()
                }
            }
        }
    }

    // Удаление cookies и данных открытого сайта: выход из учётной записи на
    // нём, сброс сохранённых настроек сайта и его пометок (например,
    // проваленной проверки антибота).
    Connections {
        target: bar.view
        ignoreUnknownSignals: true
        function onSiteDataCleared(site, records) {
            bar.appWindow.showPassiveNotification(records > 0
                ? i18nc("@info %1 site", "Данные сайта %1 удалены", site)
                : i18nc("@info %1 site", "У сайта %1 нет сохранённых данных", site));
        }
    }

    Kirigami.PromptDialog {
        id: clearSiteDialog
        readonly property string site: bar.view ? bar.view.siteName() : ""
        parent: bar.appWindow ? bar.appWindow.overlay : bar
        title: i18nc("@title:window", "Удалить данные сайта?")
        subtitle: i18nc("@info %1 site", "Будут удалены cookies, хранилища и кэш сайта %1 и его поддоменов. Вход на этом сайте придётся выполнить заново. Страница перезагрузится.", site)
        standardButtons: Kirigami.Dialog.NoButton
        customFooterActions: [
            Kirigami.Action {
                text: i18nc("@action:button", "Удалить данные")
                icon.name: "edit-delete"
                onTriggered: {
                    if (bar.view)
                        bar.view.clearSiteData();
                    clearSiteDialog.close();
                }
            },
            Kirigami.Action {
                text: i18nc("@action:button", "Отмена")
                icon.name: "dialog-cancel"
                onTriggered: clearSiteDialog.close()
            }
        ]
    }
}
