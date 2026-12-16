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

            onAccepted: {
                const target = UrlUtils.fromUserInput(text);
                if (target.toString() === "")
                    return;
                if (bar.view)
                    bar.view.url = target;
                else
                    bar.appWindow.requestTab(target, false, bar.tabs.currentIndex);
                bar.view && bar.view.forceActiveFocus();
            }
            Keys.onEscapePressed: {
                showCurrent();
                bar.view && bar.view.forceActiveFocus();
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

        DownloadsButton {}

        // Загрузка ресурсов, выделенных браузеру: всегда на виду, рядом с меню.
        ResourceIndicator {
            id: resourceIndicator
            tabs: bar.tabs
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
                QQC2.MenuSeparator {}
                QQC2.MenuItem {
                    icon.name: "zoom-in"
                    text: i18nc("@action:inmenu", "Увеличить")
                    enabled: bar.view !== null
                    onTriggered: bar.view.zoomFactor += 0.1
                }
                QQC2.MenuItem {
                    icon.name: "zoom-out"
                    text: i18nc("@action:inmenu", "Уменьшить")
                    enabled: bar.view !== null
                    onTriggered: bar.view.zoomFactor -= 0.1
                }
                QQC2.MenuItem {
                    icon.name: "zoom-original"
                    text: i18nc("@action:inmenu %1 is zoom percent", "Исходный масштаб (%1 %)", bar.view ? Math.round(bar.view.zoomFactor * 100) : 100)
                    enabled: bar.view !== null && Math.abs(bar.view.zoomFactor - 1) > 0.01
                    onTriggered: bar.view.zoomFactor = 1.0
                }
                QQC2.MenuSeparator {}
                QQC2.MenuItem {
                    icon.name: "view-fullscreen"
                    text: i18nc("@action:inmenu", "Полноэкранный режим")
                    checkable: true
                    checked: bar.appWindow.visibility === Window.FullScreen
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
}
