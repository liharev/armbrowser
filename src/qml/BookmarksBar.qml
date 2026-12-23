// SPDX-License-Identifier: GPL-3.0-or-later
//
// Панель закладок под адресной строкой (как в Firefox): значок и название
// сайта. Закладки, которые не поместились, — в меню «»» справа.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

QQC2.ToolBar {
    id: bar

    required property var appWindow

    position: QQC2.ToolBar.Header
    topPadding: 0
    bottomPadding: 0

    // Ширина кнопки закладки ограничена, чтобы длинные заголовки не
    // занимали всю панель.
    readonly property real maxButtonWidth: Kirigami.Units.gridUnit * 10

    function openBookmark(url, newTab) {
        if (newTab || !appWindow.currentView())
            appWindow.requestTab(url, newTab === true, appWindow.currentTabIndex());
        else
            appWindow.currentView().url = url;
    }

    // Значок закладки: свой (имя значка темы или файл) или значок сайта.
    // Пустая строка — нет ни того, ни другого.
    function isIconFile(customIcon) {
        return customIcon.indexOf("/") >= 0;
    }
    function iconSource(customIcon, url) {
        if (customIcon !== "")
            return isIconFile(customIcon) ? "file://" + customIcon.replace(/^file:\/\//, "") : "";
        Favicons.revision;
        const icon = Favicons.iconFor(url);
        return icon.toString() !== "" ? icon.toString() : "";
    }
    // Имя значка темы: свой значок темы или «закладка», если нет значка сайта.
    function iconName(customIcon, url) {
        if (customIcon !== "")
            return isIconFile(customIcon) ? "" : customIcon;
        return iconSource(customIcon, url) === "" ? "bookmarks" : "";
    }

    function shortTitle(title, url) {
        if (title)
            return title;
        return UrlUtils.displayString(url);
    }

    contentItem: RowLayout {
        spacing: 0

        Item {
            id: area
            Layout.fillWidth: true
            Layout.preferredHeight: Kirigami.Units.gridUnit * 1.6

            // Сколько закладок помещается: считаем по ширине кнопок.
            property int fitCount: Bookmarks.count

            Row {
                id: row
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0

                Repeater {
                    id: repeater
                    model: Bookmarks
                    delegate: QQC2.ToolButton {
                        id: button
                        required property int index
                        required property url url
                        required property string title
                        required property string customTitle
                        required property string customIcon

                        visible: index < area.fitCount
                        width: Math.min(implicitWidth, bar.maxButtonWidth)
                        height: area.height
                        text: bar.shortTitle(title, url)
                        icon.source: bar.iconSource(customIcon, url)
                        icon.name: bar.iconName(customIcon, url)
                        icon.width: Kirigami.Units.iconSizes.small
                        icon.height: Kirigami.Units.iconSizes.small
                        // Иконку от favicon не перекрашиваем в цвет темы.
                        icon.color: "transparent"
                        display: QQC2.AbstractButton.TextBesideIcon
                        onClicked: bar.openBookmark(url, false)

                        QQC2.ToolTip.text: url.toString()
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

                        // Средняя кнопка — в новой вкладке; правая — меню.
                        TapHandler {
                            acceptedButtons: Qt.MiddleButton
                            onTapped: bar.openBookmark(button.url, true)
                        }
                        TapHandler {
                            acceptedButtons: Qt.RightButton
                            onTapped: {
                                itemMenu.bookmarkIndex = button.index;
                                itemMenu.bookmarkUrl = button.url;
                                itemMenu.bookmarkTitle = button.customTitle;
                                itemMenu.bookmarkIcon = button.customIcon;
                                itemMenu.popup();
                            }
                        }
                    }
                }
            }

            // Пересчёт помещающихся закладок при изменении ширины или списка.
            function recount() {
                let used = 0;
                let n = 0;
                const available = width - overflowButton.width;
                for (let i = 0; i < repeater.count; ++i) {
                    const item = repeater.itemAt(i);
                    if (!item)
                        break;
                    const w = Math.min(item.implicitWidth, bar.maxButtonWidth);
                    if (used + w > (i === repeater.count - 1 ? width : available))
                        break;
                    used += w;
                    ++n;
                }
                fitCount = n;
            }
            onWidthChanged: Qt.callLater(recount)
            Connections {
                target: Bookmarks
                function onCountChanged() {
                    Qt.callLater(area.recount);
                }
            }
            Component.onCompleted: Qt.callLater(recount)
        }

        QQC2.ToolButton {
            id: overflowButton
            visible: area.fitCount < Bookmarks.count
            icon.name: "go-next-skip"
            text: i18nc("@action:button", "Другие закладки")
            display: QQC2.AbstractButton.IconOnly
            onClicked: overflowMenu.popup(overflowButton, 0, overflowButton.height)
            QQC2.ToolTip.text: text
            QQC2.ToolTip.visible: hovered
            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

            QQC2.Menu {
                id: overflowMenu
                Instantiator {
                    model: Bookmarks
                    delegate: QQC2.MenuItem {
                        required property int index
                        required property url url
                        required property string title
                        required property string customIcon
                        visible: index >= area.fitCount
                        height: visible ? implicitHeight : 0
                        text: bar.shortTitle(title, url)
                        icon.source: bar.iconSource(customIcon, url)
                        icon.name: bar.iconName(customIcon, url)
                        icon.color: "transparent"
                        onTriggered: bar.openBookmark(url, false)
                    }
                    onObjectAdded: (index, object) => overflowMenu.insertItem(index, object)
                    onObjectRemoved: (index, object) => overflowMenu.removeItem(object)
                }
            }
        }
    }

    QQC2.Menu {
        id: itemMenu
        property int bookmarkIndex: -1
        property url bookmarkUrl
        property string bookmarkTitle
        property string bookmarkIcon
        QQC2.MenuItem {
            icon.name: "tab-new"
            text: i18nc("@action:inmenu", "Открыть в новой вкладке")
            onTriggered: bar.openBookmark(itemMenu.bookmarkUrl, true)
        }
        QQC2.MenuItem {
            icon.name: "document-edit"
            text: i18nc("@action:inmenu", "Изменить…")
            onTriggered: editDialog.edit(itemMenu.bookmarkIndex, itemMenu.bookmarkUrl, itemMenu.bookmarkTitle, itemMenu.bookmarkIcon)
        }
        QQC2.MenuSeparator {}
        QQC2.MenuItem {
            icon.name: "bookmark-remove"
            text: i18nc("@action:inmenu", "Удалить закладку")
            onTriggered: Bookmarks.remove(itemMenu.bookmarkIndex)
        }
    }

    BookmarkEditDialog {
        id: editDialog
        parent: bar.appWindow.overlay
    }
}
