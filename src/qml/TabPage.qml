// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

Item {
    id: page

    required property TabModel tabs
    required property var appWindow
    required property int index
    required property int uid
    required property url initialUrl
    required property var adopt
    required property bool unloaded

    readonly property bool current: index === tabs.currentIndex
    visible: current

    Loader {
        id: loader
        anchors.fill: parent
        // Выгруженная вкладка не держит процесс страницы: остаются только
        // адрес и заголовок в модели.
        active: !page.unloaded
        sourceComponent: webViewComponent
        onItemChanged: {
            if (item)
                page.tabs.attachView(page.uid, item);
            else
                page.tabs.detachView(page.uid);
        }
    }

    Component {
        id: webViewComponent

        ArmWebView {
            id: web
            active: page.current
            focus: page.current
            adopt: page.adopt

            Component.onCompleted: {
                // Адрес берём из модели в момент создания: свойство делегата
                // initialUrl после выгрузки может обновиться позже, и тогда
                // вкладка открывалась бы пустой (Telegram, WhatsApp).
                const target = page.tabs.loadUrl(page.uid);
                if (!page.adopt && target.toString() !== "")
                    url = target;
            }

            function pushState() {
                page.tabs.updateState(page.uid, title, url, loading, playingAudio);
                // В историю — когда страница загрузилась или сменила заголовок.
                if (!loading)
                    History.addVisit(url, title);
            }
            // Значок сайта для вкладки и закладок: берём адрес из <link rel=icon>
            // (крупный apple-touch-icon лучше смотрится на экране 1,25×).
            function requestFavicon() {
                if (loading || !url.toString().startsWith("http"))
                    return;
                const pageUrl = url;
                runJavaScript("(function(){var l=document.querySelector('link[rel=\\'apple-touch-icon\\']')||document.querySelector('link[rel~=\\'icon\\']');return l?l.href:'';})()",
                              result => {
                                  let href = "";
                                  try { href = JSON.parse(result || '""'); } catch (e) {}
                                  Favicons.request(pageUrl, href);
                              });
            }
            onTitleChanged: pushState()
            onUrlChanged: pushState()
            onLoadingChanged: {
                pushState();
                requestFavicon();
            }
            onPlayingAudioChanged: pushState()

            onNewWindowRequested: handle => page.tabs.openAdoptedTab(handle, false, page.index)
            onOpenInNewTabRequested: (url, background) => page.appWindow.requestTab(url, background, page.index)
            onWebProcessReported: (nsPid, startTime) => Resources.registerTabProcess(page.uid, nsPid, startTime)
            onCloseRequested: page.tabs.closeTab(page.index)
            onFullscreenRequested: fullscreen => page.appWindow.setContentFullscreen(fullscreen)

            onScriptDialogRequested: request => {
                const dialog = scriptDialogComponent.createObject(page.appWindow.overlay, { request: request });
                dialog.open();
            }
            onFileChooserRequested: request => {
                const dialog = fileDialogComponent.createObject(page, { request: request });
                dialog.open();
            }
            onWebProcessTerminated: reason => crashMessage.show(reason)
            onContextMenuRequested: info => contextMenu.show(info)

            PageContextMenu {
                id: contextMenu
                view: web
                appWindow: page.appWindow
                tabIndex: page.index
            }
        }
    }

    // Сообщение об аварийном завершении страницы — с действием, как требует HIG.
    Kirigami.InlineMessage {
        id: crashMessage
        property string reason
        function show(r) {
            reason = r;
            visible = true;
        }
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Kirigami.Units.largeSpacing
        type: Kirigami.MessageType.Error
        showCloseButton: true
        visible: false
        text: reason === "memory-limit"
              ? i18nc("@info", "Страница использовала слишком много памяти и была остановлена.")
              : i18nc("@info", "Страница неожиданно завершила работу.")
        actions: [
            Kirigami.Action {
                icon.name: "view-refresh"
                text: i18nc("@action:button", "Загрузить заново")
                onTriggered: {
                    crashMessage.visible = false;
                    loader.item && loader.item.reload();
                }
            }
        ]
    }

    Component {
        id: scriptDialogComponent
        ScriptDialog {}
    }

    Component {
        id: fileDialogComponent
        FileDialog {
            id: fileDialog
            property FileChooserRequest request
            fileMode: request && request.multiple ? FileDialog.OpenFiles : FileDialog.OpenFile
            nameFilters: request ? request.nameFilters.concat([i18nc("@item:inlistbox", "Все файлы (*)")]) : []
            onAccepted: {
                request.select(fileMode === FileDialog.OpenFiles ? selectedFiles : [selectedFile]);
                destroy();
            }
            onRejected: {
                request.cancel();
                destroy();
            }
        }
    }
}
