// SPDX-License-Identifier: GPL-3.0-or-later
//
// Контекстное меню страницы. Пункты зависят от того, что под курсором:
// ссылка, изображение, видео, поле ввода или выделенный текст.
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.armbrowser

QQC2.Menu {
    id: menu

    required property ArmWebView view
    required property var appWindow
    required property int tabIndex

    property var info: ({})
    readonly property string link: info.link || ""
    readonly property string image: info.image || ""
    readonly property string media: info.media || ""
    readonly property bool editable: info.editable === true
    readonly property bool selection: info.selection === true
    readonly property bool plainPage: !link && !image && !media && !editable && !selection

    function show(i) {
        info = i;
        popup(view, i.x, i.y);
    }

    // Скрытые пункты не должны оставлять пустых строк.
    component Entry: QQC2.MenuItem {
        height: visible ? implicitHeight : 0
    }
    component Divider: QQC2.MenuSeparator {
        height: visible ? implicitHeight : 0
    }

    // --- Ссылка ---
    Entry {
        visible: menu.link !== ""
        icon.name: "tab-new"
        text: i18nc("@action:inmenu", "Открыть ссылку в новой вкладке")
        onTriggered: menu.appWindow.requestTab(menu.link, true, menu.tabIndex)
    }
    Entry {
        visible: menu.link !== ""
        icon.name: "edit-copy"
        text: i18nc("@action:inmenu", "Копировать адрес ссылки")
        onTriggered: UrlUtils.copyToClipboard(menu.link)
    }
    Entry {
        visible: menu.link !== ""
        icon.name: "document-save"
        text: i18nc("@action:inmenu", "Сохранить ссылку")
        onTriggered: menu.view.download(menu.link)
    }
    Divider { visible: menu.link !== "" && (menu.image !== "" || menu.media !== "" || menu.selection) }

    // --- Изображение ---
    Entry {
        visible: menu.image !== ""
        icon.name: "tab-new"
        text: i18nc("@action:inmenu", "Открыть изображение в новой вкладке")
        onTriggered: menu.appWindow.requestTab(menu.image, true, menu.tabIndex)
    }
    Entry {
        visible: menu.image !== ""
        icon.name: "edit-copy"
        text: i18nc("@action:inmenu", "Копировать адрес изображения")
        onTriggered: UrlUtils.copyToClipboard(menu.image)
    }
    Entry {
        visible: menu.image !== ""
        icon.name: "document-save"
        text: i18nc("@action:inmenu", "Сохранить изображение")
        onTriggered: menu.view.download(menu.image)
    }

    // --- Видео и звук ---
    Entry {
        visible: menu.media !== ""
        icon.name: "edit-copy"
        text: i18nc("@action:inmenu", "Копировать адрес видео")
        onTriggered: UrlUtils.copyToClipboard(menu.media)
    }
    Entry {
        visible: menu.media !== ""
        icon.name: "document-save"
        text: i18nc("@action:inmenu", "Сохранить видео")
        onTriggered: menu.view.download(menu.media)
    }

    // --- Правка ---
    Entry {
        visible: menu.editable
        icon.name: "edit-undo"
        text: i18nc("@action:inmenu", "Отменить")
        onTriggered: menu.view.executeEditingCommand("Undo")
    }
    Divider { visible: menu.editable }
    Entry {
        visible: menu.editable
        icon.name: "edit-cut"
        text: i18nc("@action:inmenu", "Вырезать")
        onTriggered: menu.view.executeEditingCommand("Cut")
    }
    Entry {
        visible: menu.editable || menu.selection
        icon.name: "edit-copy"
        text: i18nc("@action:inmenu", "Копировать")
        onTriggered: menu.view.executeEditingCommand("Copy")
    }
    Entry {
        visible: menu.editable
        icon.name: "edit-paste"
        text: i18nc("@action:inmenu", "Вставить")
        onTriggered: menu.view.executeEditingCommand("Paste")
    }
    Entry {
        visible: menu.editable
        icon.name: "edit-select-all"
        text: i18nc("@action:inmenu", "Выделить всё")
        onTriggered: menu.view.executeEditingCommand("SelectAll")
    }

    // --- Страница ---
    Entry {
        visible: menu.plainPage
        icon.name: "go-previous"
        text: i18nc("@action:inmenu", "Назад")
        enabled: menu.view.canGoBack
        onTriggered: menu.view.goBack()
    }
    Entry {
        visible: menu.plainPage
        icon.name: "go-next"
        text: i18nc("@action:inmenu", "Вперёд")
        enabled: menu.view.canGoForward
        onTriggered: menu.view.goForward()
    }
    Entry {
        visible: menu.plainPage
        icon.name: "view-refresh"
        text: i18nc("@action:inmenu", "Обновить")
        onTriggered: menu.view.reload()
    }
    Divider { visible: menu.plainPage }
    Entry {
        visible: menu.plainPage
        icon.name: "edit-select-all"
        text: i18nc("@action:inmenu", "Выделить всё")
        onTriggered: menu.view.executeEditingCommand("SelectAll")
    }
    Entry {
        visible: menu.plainPage
        icon.name: "edit-copy"
        text: i18nc("@action:inmenu", "Копировать адрес страницы")
        onTriggered: UrlUtils.copyToClipboard(menu.view.url.toString())
    }
}
