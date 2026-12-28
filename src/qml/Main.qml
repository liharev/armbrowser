// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Window
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.settings as KirigamiSettings
import org.armbrowser

Kirigami.AbstractApplicationWindow {
    id: root

    property list<string> startUrls
    // Окно без системного заголовка: вкладки в самом верху (как Firefox).
    // Задаётся при запуске (из настроек), смена — после перезапуска.
    property bool frameless: false
    flags: frameless ? (Qt.Window | Qt.FramelessWindowHint) : Qt.Window
    // Прошлый процесс завис (сбой драйвера GPU) и был перезапущен сторожем.
    property bool restartedAfterHang: false
    // Страница запросила полноэкранный режим (например, видео).
    property bool contentFullscreen: false
    // Полноэкранный режим из меню или по F11: страница на весь экран без
    // панелей браузера, выход — Esc или F11.
    property bool userFullscreen: false
    readonly property bool chromeHidden: contentFullscreen || userFullscreen
    // Вид окна до входа в полноэкранный режим — в него и возвращаемся.
    property int visibilityBeforeFullscreen: Window.Windowed

    // Размер и вид окна — как при прошлом закрытии (WindowState), иначе
    // размер по умолчанию. Положение запоминает правило KWin.
    width: WindowState.normalWidth > 0 ? WindowState.normalWidth : Kirigami.Units.gridUnit * 64
    height: WindowState.normalHeight > 0 ? WindowState.normalHeight : Kirigami.Units.gridUnit * 40
    minimumWidth: Kirigami.Units.gridUnit * 22
    minimumHeight: Kirigami.Units.gridUnit * 16

    title: {
        const view = tabModel.currentView;
        const pageTitle = view && view.title ? view.title : "";
        return pageTitle ? i18nc("@title:window %1 is the page title", "%1 — ARM Browser", pageTitle)
                         : i18nc("@title:window", "ARM Browser");
    }

    TabModel {
        id: tabModel
        onLastTabClosed: root.close()
        Component.onCompleted: Resources.tabModel = tabModel
    }

    Connections {
        target: Resources
        function onBudgetExceeded() {
            budgetMessage.visible = true;
        }
    }

    // Все новые вкладки открываются через проверку бюджета ресурсов: если
    // вкладка не помещается, вместо неё показывается сообщение с выбором.
    // Исключение — окна, открытые самой страницей (window.open): движок
    // создаёт их сразу, в процессе открывшей страницы.
    function requestTab(url, background, afterIndex) {
        const check = Resources.checkNewTab(url);
        if (check.allowed) {
            tabModel.openTab(url, background, afterIndex);
            return true;
        }
        admission.ask({ url: url, background: background, afterIndex: afterIndex }, check);
        return false;
    }

    // Адреса от повторного запуска браузера (ссылка из другой программы,
    // когда он браузер по умолчанию): открываем вкладками в этом окне.
    function openExternalUrls(urls) {
        if (root.visibility === Window.Minimized)
            root.showNormal();
        for (let i = 0; i < urls.length; ++i)
            requestTab(urls[i], false, tabModel.count - 1);
        root.raise();
        root.requestActivate();
    }

    function newTab() {
        if (requestTab("about:blank", false, tabModel.count - 1))
            toolBar.focusAddress();
    }

    function currentView() {
        return tabModel.currentView;
    }

    // Как в Firefox: фокус клавиатуры — на странице активной вкладки (при
    // запуске, переключении вкладок, открытии ссылки). Без фокуса страница
    // считает себя фоновой (document.hasFocus() === false), и некоторые
    // сайты откладывают работу до щелчка по ним: eXpress не показывал QR-код.
    // Пустая новая вкладка оставляет фокус в адресной строке.
    function focusCurrentPage() {
        const view = tabModel.currentView;
        if (!view)
            return;
        const u = view.url.toString();
        if (u === "" || u === "about:blank")
            return;
        view.forceActiveFocus(Qt.OtherFocusReason);
    }
    Connections {
        target: tabModel
        function onCurrentViewChanged() {
            Qt.callLater(root.focusCurrentPage);
        }
    }

    function showDownloads() {
        toolBar.showDownloads();
    }

    function currentTabIndex() {
        return tabModel.currentIndex;
    }

    function showLibrary(page) {
        libraryDialog.openPage(page);
    }

    function toggleBookmark() {
        const view = tabModel.currentView;
        if (view && view.url.toString().startsWith("http"))
            Bookmarks.toggle(view.url, view.title);
    }

    // module — раздел окна настроек ("performance" и т. п.).
    function showSettings(module) {
        settingsView.open(module || "");
    }

    function closeCurrentTab() {
        tabModel.closeTab(tabModel.currentIndex);
    }

    function saveWindowState() {
        if (root.visibility === Window.Windowed)
            WindowState.update(root.width, root.height, false);
        else if (root.visibility === Window.Maximized)
            WindowState.update(0, 0, true);
        // Полноэкранный и свёрнутый виды не запоминаем: при следующем
        // запуске окно откроется таким, каким было до них.
    }
    Timer {
        id: windowStateTimer
        interval: 500
        onTriggered: root.saveWindowState()
    }
    onWidthChanged: windowStateTimer.restart()
    onHeightChanged: windowStateTimer.restart()
    onVisibilityChanged: {
        windowStateTimer.restart();
        // Полноэкранный режим сняли средствами KWin: панели возвращаем.
        if (root.visibility !== Window.FullScreen && root.visibility !== Window.Hidden && root.chromeHidden) {
            root.contentFullscreen = false;
            root.userFullscreen = false;
        }
    }
    onClosing: {
        root.saveWindowState();
        WindowState.flush();
    }

    function printCurrentPage() {
        if (tabModel.currentView)
            Printing.printView(tabModel.currentView, false);
    }

    Connections {
        target: Printing
        function onFinished(message) {
            root.showPassiveNotification(message, "long");
        }
    }

    // PDF от сайта (например, «Печать» в Яндекс Документах) — в окне просмотра.
    Connections {
        target: Downloads
        function onPdfReady(path, title, printNow) {
            // Окно загружается только здесь: без модуля QtQuick.Pdf
            // (qml6-module-qtquick-pdf) не откроется лишь просмотр PDF.
            const component = Qt.createComponent("org.armbrowser", "PdfViewer");
            if (component.status !== Component.Ready) {
                console.warn("Просмотр PDF недоступен:", component.errorString());
                Qt.openUrlExternally("file://" + path);
                return;
            }
            const viewer = component.createObject(null, { path: path, documentTitle: title, printNow: printNow });
            viewer.show();
            viewer.raise();
            viewer.requestActivate();
        }
    }

    function enterFullscreen() {
        if (root.visibility !== Window.FullScreen) {
            root.visibilityBeforeFullscreen = root.visibility === Window.Maximized ? Window.Maximized : Window.Windowed;
            WindowState.setFullscreen(root, true);
        }
    }

    function exitFullscreen() {
        contentFullscreen = false;
        userFullscreen = false;
        if (root.visibility !== Window.FullScreen)
            return;
        // Флаг «развёрнуто» сохранился — окно вернётся в прежний вид.
        WindowState.setFullscreen(root, false);
    }

    function setContentFullscreen(fullscreen) {
        if (fullscreen) {
            contentFullscreen = true;
            enterFullscreen();
        } else if (!userFullscreen) {
            exitFullscreen();
        } else {
            contentFullscreen = false;
        }
    }

    function toggleFullscreen() {
        if (root.chromeHidden || root.visibility === Window.FullScreen) {
            exitFullscreen();
        } else {
            userFullscreen = true;
            enterFullscreen();
            showPassiveNotification(i18nc("@info", "Полноэкранный режим. Нажмите Esc, чтобы выйти."), "short");
        }
    }

    header: ColumnLayout {
        spacing: 0
        visible: !root.chromeHidden

        // Как в Firefox: вкладки сверху, под ними адресная строка с
        // кнопками, индикатором ресурсов и меню, ниже — панель закладок.
        TabStrip {
            Layout.fillWidth: true
            tabs: tabModel
            appWindow: root
            frameless: root.frameless
        }

        BrowserToolBar {
            id: toolBar
            Layout.fillWidth: true
            tabs: tabModel
            appWindow: root
        }

        BookmarksBar {
            Layout.fillWidth: true
            appWindow: root
            visible: Bookmarks.count > 0 && AppSettings.showBookmarksBar
        }

        AdmissionMessage {
            id: admission
            Layout.fillWidth: true
            tabs: tabModel
        }

        Kirigami.InlineMessage {
            id: budgetMessage
            Layout.fillWidth: true
            visible: false
            type: Kirigami.MessageType.Error
            position: Kirigami.InlineMessage.Position.Header
            showCloseButton: true
            text: i18nc("@info", "Текущему сайту не хватает памяти, выделенной браузеру, а фоновых вкладок для выгрузки не осталось. Сайт может работать медленно.")
            actions: [
                Kirigami.Action {
                    icon.name: "configure"
                    text: i18nc("@action:button", "Изменить предел памяти")
                    onTriggered: {
                        budgetMessage.visible = false;
                        toolBar.showResources();
                    }
                }
            ]
        }

        Kirigami.Separator {
            Layout.fillWidth: true
        }
    }

    // Страницы вкладок. Показывается только текущая; остальные сняты с экрана.
    Item {
        id: pages
        anchors.fill: parent

        Repeater {
            model: tabModel
            delegate: TabPage {
                tabs: tabModel
                appWindow: root
                width: pages.width
                height: pages.height
            }
        }
    }

    // Адрес ссылки под курсором, как строка состояния, но без отдельной полосы.
    QQC2.Label {
        id: linkHint
        readonly property string link: tabModel.currentView ? tabModel.currentView.hoveredLink : ""
        visible: link.length > 0
        text: link
        elide: Text.ElideMiddle
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        width: Math.min(implicitWidth + leftPadding + rightPadding, parent.width / 2)
        leftPadding: Kirigami.Units.smallSpacing
        rightPadding: Kirigami.Units.smallSpacing
        topPadding: Kirigami.Units.smallSpacing / 2
        bottomPadding: Kirigami.Units.smallSpacing / 2
        background: Rectangle {
            color: Kirigami.Theme.backgroundColor
            border.color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.2)
            radius: Kirigami.Units.cornerRadius
        }
    }

    // Настройки — отдельное окно KDE со списком разделов (Kirigami Addons),
    // как в других приложениях Plasma.
    KirigamiSettings.ConfigurationView {
        id: settingsView
        title: i18nc("@title:window", "Настройки — ARM Browser")
        modules: [
            KirigamiSettings.ConfigurationModule {
                moduleId: "general"
                text: i18nc("@title", "Общие")
                icon.name: "preferences-system-symbolic"
                page: () => Qt.createComponent("org.armbrowser", "SettingsGeneralPage")
                initialProperties: () => ({ appWindowFrameless: root.frameless })
            },
            KirigamiSettings.ConfigurationModule {
                moduleId: "network"
                text: i18nc("@title", "Сеть")
                icon.name: "network-wired-symbolic"
                page: () => Qt.createComponent("org.armbrowser", "SettingsNetworkPage")
            },
            KirigamiSettings.ConfigurationModule {
                moduleId: "performance"
                text: i18nc("@title", "Производительность")
                icon.name: "speedometer"
                page: () => Qt.createComponent("org.armbrowser", "SettingsPerformancePage")
            },
            KirigamiSettings.ConfigurationModule {
                moduleId: "adblock"
                text: i18nc("@title", "Блокировка рекламы")
                icon.name: "preferences-web-browser-adblock"
                page: () => Qt.createComponent("org.armbrowser", "SettingsAdBlockPage")
            },
            KirigamiSettings.ConfigurationModule {
                moduleId: "identity"
                text: i18nc("@title", "Представление для сайтов")
                icon.name: "preferences-web-browser-identification"
                page: () => Qt.createComponent("org.armbrowser", "SettingsIdentityPage")
            },
            KirigamiSettings.ConfigurationModule {
                moduleId: "sites"
                text: i18nc("@title", "Сайты")
                icon.name: "preferences-web-browser-cookies"
                page: () => Qt.createComponent("org.armbrowser", "SettingsSitesPage")
            }
        ]
    }

    // Без системной рамки края окна для изменения размера — свои.
    WindowResizeEdges {
        parent: root.contentItem.parent
        appWindow: root
        enabled: root.frameless
        visible: root.frameless && root.visibility === Window.Windowed
    }

    LibraryDialog {
        id: libraryDialog
        appWindow: root
    }

    // --- Горячие клавиши ---------------------------------------------------
    Shortcut { sequences: [StandardKey.Preferences, "Ctrl+Shift+,"]; onActivated: root.showSettings() }
    Shortcut { sequence: "Ctrl+D"; onActivated: root.toggleBookmark() }
    Shortcut { sequence: StandardKey.Print; onActivated: root.printCurrentPage() }
    Shortcut { sequences: ["Ctrl+Shift+O", "Ctrl+B"]; onActivated: root.showLibrary(0) }
    Shortcut { sequence: "Ctrl+H"; onActivated: root.showLibrary(1) }
    Shortcut { sequence: "Ctrl+Shift+Y"; onActivated: root.showDownloads() }
    Shortcut { sequence: "Ctrl+Shift+B"; onActivated: AppSettings.showBookmarksBar = !AppSettings.showBookmarksBar }
    Shortcut { sequences: [StandardKey.AddTab]; onActivated: root.newTab() }
    Shortcut { sequences: [StandardKey.Close]; onActivated: root.closeCurrentTab() }
    Shortcut { sequences: ["Ctrl+L", "Alt+D", "F6"]; onActivated: toolBar.focusAddress() }
    Shortcut { sequences: [StandardKey.Refresh, "Ctrl+R"]; onActivated: tabModel.currentView && tabModel.currentView.reload() }
    Shortcut { sequences: ["Ctrl+Shift+R", "Shift+F5"]; onActivated: tabModel.currentView && tabModel.currentView.reloadBypassCache() }
    Shortcut { sequences: [StandardKey.Back]; onActivated: tabModel.currentView && tabModel.currentView.goBack() }
    Shortcut { sequences: [StandardKey.Forward]; onActivated: tabModel.currentView && tabModel.currentView.goForward() }
    Shortcut { sequences: [StandardKey.NextChild, "Ctrl+PgDown"]; onActivated: tabModel.currentIndex = (tabModel.currentIndex + 1) % tabModel.count }
    Shortcut { sequences: [StandardKey.PreviousChild, "Ctrl+PgUp"]; onActivated: tabModel.currentIndex = (tabModel.currentIndex - 1 + tabModel.count) % tabModel.count }
    // Масштаб страницы — в единицах KDE: 100 % страницы выглядят как масштаб
    // экрана в «Параметрах системы» (125 %), его и показываем исходным.
    readonly property real screenScale: tabModel.currentView && tabModel.currentView.screenScale > 0
        ? tabModel.currentView.screenScale : 1
    readonly property int screenScalePercent: Math.round(screenScale * 100)
    function zoomPercent(view) {
        return view ? Math.round(view.zoomFactor * screenScale * 100) : screenScalePercent;
    }
    function setZoomPercent(view, percent) {
        if (view)
            view.zoomFactor = Math.max(50, Math.min(500, percent)) / 100 / screenScale;
    }
    // Шаг — 10 % в тех же единицах, с округлением до десятков.
    function zoomStep(direction) {
        const view = tabModel.currentView;
        if (!view)
            return;
        const p = zoomPercent(view);
        setZoomPercent(view, direction > 0 ? Math.floor(p / 10) * 10 + 10 : Math.ceil(p / 10) * 10 - 10);
    }
    QQC2.Action {
        id: zoomInActionItem
        icon.name: "zoom-in"
        text: i18nc("@action:inmenu", "Увеличить")
        shortcut: StandardKey.ZoomIn
        enabled: tabModel.currentView !== null
        onTriggered: root.zoomStep(1)
    }
    QQC2.Action {
        id: zoomOutActionItem
        icon.name: "zoom-out"
        text: i18nc("@action:inmenu", "Уменьшить")
        shortcut: StandardKey.ZoomOut
        enabled: tabModel.currentView !== null
        onTriggered: root.zoomStep(-1)
    }
    QQC2.Action {
        id: zoomResetActionItem
        icon.name: "zoom-original"
        text: i18nc("@action:inmenu %1 is the screen scale in KDE settings", "Исходный масштаб (%1 %)", root.screenScalePercent)
        shortcut: "Ctrl+0"
        enabled: tabModel.currentView !== null && Math.abs(tabModel.currentView.zoomFactor - 1) > 0.001
        onTriggered: tabModel.currentView.zoomFactor = 1.0
    }
    property alias zoomInAction: zoomInActionItem
    property alias zoomOutAction: zoomOutActionItem
    property alias zoomResetAction: zoomResetActionItem
    // На многих раскладках «+» набирается как Ctrl+=.
    Shortcut { sequence: "Ctrl+="; onActivated: root.zoomStep(1) }
    Shortcut { sequences: [StandardKey.FullScreen, "F11"]; onActivated: root.toggleFullscreen() }
    Shortcut {
        sequence: "Escape"
        enabled: root.chromeHidden || root.visibility === Window.FullScreen
        onActivated: root.exitFullscreen()
    }

    Component.onCompleted: {
        if (WindowState.maximized)
            root.showMaximized();
        // Вкладки прошлого сеанса — в том же порядке; загружается только
        // активная, остальные — когда их откроют.
        const restored = tabModel.restoreSession();
        if (restartedAfterHang)
            showPassiveNotification(i18nc("@info", "Браузер перестал отвечать и был перезапущен. Вкладки восстановлены."), "long");
        if (startUrls.length === 0) {
            if (!restored) {
                tabModel.openTab("about:blank", false, -1);
                toolBar.focusAddress();
            }
        } else if (restored) {
            for (let i = 0; i < startUrls.length; ++i)
                tabModel.openTab(startUrls[i], i > 0, tabModel.count - 1);
        } else {
            // Первый адрес открывается сразу, остальные — если помещаются в
            // бюджет, иначе вкладкой без страницы (загрузится при открытии).
            tabModel.openTab(startUrls[0], false, -1);
            for (let i = 1; i < startUrls.length; ++i) {
                if (Resources.checkNewTab(startUrls[i]).allowed)
                    tabModel.openTab(startUrls[i], true, tabModel.count - 1);
                else
                    tabModel.openUnloadedTab(startUrls[i], tabModel.count - 1);
            }
        }
    }
}
