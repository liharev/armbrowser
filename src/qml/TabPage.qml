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

    // Когда страницу последний раз перезапустили сами после сбоя её
    // процесса: если процесс снова упал сразу, сообщаем пользователю,
    // а не перезапускаем по кругу.
    property double lastAutoRestart: 0

    // Активная страница перестала отвечать? Признаку движка не верим на
    // слово: после заморозки фоновой вкладки он остаётся «не отвечает» и
    // тогда, когда страница уже работает. Пока он такой, раз в 10 секунд
    // проверяем страницу сами (она должна выполнить крохотный скрипт), и
    // сообщение показываем, только если она не ответила за 10 секунд.
    // Только что размороженной вкладке (её память подкачивается обратно)
    // даём полминуты.
    function checkResponsive() {
        const view = loader.item;
        if (!view || !page.current) {
            probeTimer.stop();
            return;
        }
        if (view.webProcessResponsive && view.pageAnswering) {
            probeTimer.stop();
            hangMessage.visible = false;
            return;
        }
        if (!probeTimer.running) {
            probeTimer.firstProbe = true;
            probeTimer.start();
            probeTimer.triggered();
        }
    }
    onCurrentChanged: if (current) Qt.callLater(checkResponsive); else probeTimer.stop()

    Timer {
        id: probeTimer
        property bool firstProbe: true
        interval: 10000
        repeat: true
        onTriggered: {
            const view = loader.item;
            if (!view || !page.current) {
                stop();
                return;
            }
            const timeout = firstProbe && Resources.recentlyThawed(page.uid) ? 30000 : 10000;
            firstProbe = false;
            view.probePage(timeout);
        }
    }

    function pageAnsweringChanged() {
        const view = loader.item;
        if (!view || !page.current)
            return;
        if (view.pageAnswering) {
            hangMessage.visible = false;
            if (view.webProcessResponsive)
                probeTimer.stop();
            return;
        }
        // Страница действительно не отвечает. Если при этом висят запросы к
        // сайту, причина — сеть: показываем сообщение о соединении.
        Resources.thawAll(i18nc("@info:status", "активная вкладка не отвечает"));
        if (!view.networkStalled)
            hangMessage.visible = true;
    }

    function unloadAfterCrash() {
        if (!page.current && !page.unloaded)
            page.tabs.setUnloaded(page.index, true);
    }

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
            // Под предупреждением о сертификате клавиатура не уходит в страницу.
            focus: page.current && !certificateWarning.shown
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
                // Заглушка под предупреждением о сертификате — не посещение.
                if (!loading && certificateError.url === undefined)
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
            // Вкладка открылась только ради скачивания: файл уже в «Загрузках».
            // Единственную вкладку окна не закрываем.
            onDownloadOnlyTab: if (page.tabs.count > 1) Qt.callLater(() => page.tabs.closeTab(page.tabs.indexOfUid(page.uid)))
            onFullscreenRequested: fullscreen => page.appWindow.setContentFullscreen(fullscreen)

            onScriptDialogRequested: request => {
                const dialog = scriptDialogComponent.createObject(page.appWindow.overlay, { request: request });
                dialog.open();
            }
            onFileChooserRequested: request => {
                const dialog = fileDialogComponent.createObject(page, { request: request });
                dialog.open();
            }
            onWebProcessResponsiveChanged: page.checkResponsive()
            onPageAnsweringChanged: page.pageAnsweringChanged()
            // window.print(): страница ждёт, пока печать не закончится.
            onPrintRequested: Qt.callLater(() => Printing.printView(web, true))
            onWebProcessTerminated: reason => {
                console.warn("Процесс страницы завершился:", reason, url);
                hangMessage.visible = false;
                // Зависший процесс завершён по кнопке «Перезапустить страницу».
                if (reason === "terminated") {
                    reload();
                    return;
                }
                if (!page.current) {
                    // Фоновую вкладку выгружаем: при возврате на неё
                    // страница загрузится заново сама (Max, Telegram).
                    // Не из обработчика сигнала самого вида: выгрузка его удаляет.
                    Qt.callLater(page.unloadAfterCrash);
                    return;
                }
                if (Date.now() - page.lastAutoRestart > 60000) {
                    page.lastAutoRestart = Date.now();
                    reload();
                    return;
                }
                crashMessage.show(reason);
            }
            onPermissionRequested: request => permissionMessage.ask(request)
            onContextMenuRequested: info => contextMenu.show(info)

            PageContextMenu {
                id: contextMenu
                view: web
                appWindow: page.appWindow
                tabIndex: page.index
            }
        }
    }

    CertificateWarning {
        id: certificateWarning
        anchors.fill: parent
        z: 1
        view: loader.item
        canCloseTab: page.tabs.count > 1
        onCloseTabRequested: Qt.callLater(() => page.tabs.closeTab(page.tabs.indexOfUid(page.uid)))
    }

    // Запрос доступа к камере, микрофону или экрану — как в Firefox:
    // разрешить или запретить, с возможностью запомнить решение для сайта.
    Kirigami.InlineMessage {
        id: permissionMessage
        property PermissionRequest request: null
        property bool remember: true

        function ask(r) {
            if (request)
                request.deny(false); // новый запрос заменяет старый
            request = r;
            remember = true;
            visible = true;
        }
        function answer(allow) {
            if (!request)
                return;
            const r = request;
            request = null;
            visible = false;
            allow ? r.allow(remember) : r.deny(remember);
        }

        Connections {
            target: permissionMessage.request
            function onFinished() {
                permissionMessage.request = null;
                permissionMessage.visible = false;
            }
        }

        readonly property string what: {
            if (!request)
                return "";
            if (request.display)
                return request.microphone ? i18nc("@info", "к экрану и микрофону") : i18nc("@info", "к экрану");
            if (request.camera && request.microphone)
                return i18nc("@info", "к камере и микрофону");
            return request.camera ? i18nc("@info", "к камере") : i18nc("@info", "к микрофону");
        }

        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Kirigami.Units.largeSpacing
        z: 2
        type: Kirigami.MessageType.Information
        icon.source: request && request.camera ? "camera-web" : request && request.display ? "video-display" : "audio-input-microphone"
        showCloseButton: false
        visible: false
        text: request ? i18nc("@info %1 site %2 devices", "Сайт <b>%1</b> запрашивает доступ %2.", request.site.replace(/^https?:\/\//, ""), what) : ""
        actions: [
            Kirigami.Action {
                text: i18nc("@option:check", "Запомнить для сайта")
                checkable: true
                checked: permissionMessage.remember
                onToggled: permissionMessage.remember = checked
            },
            Kirigami.Action {
                icon.name: "dialog-ok-apply"
                text: i18nc("@action:button", "Разрешить")
                onTriggered: permissionMessage.answer(true)
            },
            Kirigami.Action {
                icon.name: "dialog-cancel"
                text: i18nc("@action:button", "Запретить")
                onTriggered: permissionMessage.answer(false)
            }
        ]
    }

    // Запросы к сайту давно без ответа — похоже, оборвалось соединение.
    // Перезапуск сетевого процесса открывает соединения заново (без
    // перезапуска браузера: вкладки и вход на сайты сохраняются).
    Kirigami.InlineMessage {
        id: stallMessage
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Kirigami.Units.largeSpacing
        z: 2
        type: Kirigami.MessageType.Warning
        showCloseButton: true
        visible: page.current && loader.item !== null && loader.item.networkStalled
        onVisibleChanged: if (visible) hangMessage.visible = false
        text: i18nc("@info", "Сайт не отвечает: похоже, оборвалось соединение.")
        actions: [
            Kirigami.Action {
                icon.name: "network-connect"
                text: i18nc("@action:button", "Восстановить соединение")
                onTriggered: loader.item && loader.item.resetNetwork()
            }
        ]
    }

    Kirigami.InlineMessage {
        id: hangMessage
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: Kirigami.Units.largeSpacing
        z: 2
        type: Kirigami.MessageType.Warning
        showCloseButton: true
        visible: false
        text: i18nc("@info", "Страница не отвечает.")
        actions: [
            Kirigami.Action {
                icon.name: "view-refresh"
                text: i18nc("@action:button", "Перезапустить страницу")
                onTriggered: {
                    hangMessage.visible = false;
                    loader.item && loader.item.restartWebProcess();
                }
            }
        ]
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
