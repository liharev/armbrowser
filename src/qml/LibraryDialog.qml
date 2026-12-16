// SPDX-License-Identifier: GPL-3.0-or-later
//
// Закладки и история: две вкладки, поиск, открытие и удаление записей.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

Kirigami.Dialog {
    id: dialog

    required property var appWindow
    // 0 — закладки, 1 — история.
    property alias page: tabBar.currentIndex

    function openPage(index) {
        page = index;
        search.text = "";
        open();
        search.forceActiveFocus();
    }

    title: i18nc("@title:window", "Закладки и история")
    standardButtons: Kirigami.Dialog.NoButton
    preferredWidth: Kirigami.Units.gridUnit * 32
    preferredHeight: Kirigami.Units.gridUnit * 28
    padding: 0

    readonly property var sourceModel: page === 0 ? Bookmarks : History
    readonly property bool searching: search.text.trim().length > 0

    header: ColumnLayout {
        spacing: 0
        QQC2.TabBar {
            id: tabBar
            Layout.fillWidth: true
            QQC2.TabButton {
                icon.name: "bookmarks"
                text: i18nc("@title:tab", "Закладки")
            }
            QQC2.TabButton {
                icon.name: "view-history"
                text: i18nc("@title:tab", "История")
            }
        }
        Kirigami.SearchField {
            id: search
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.smallSpacing
        }
    }

    footer: QQC2.DialogButtonBox {
        QQC2.Button {
            visible: dialog.page === 1
            icon.name: "edit-clear-history"
            text: i18nc("@action:button", "Очистить историю")
            onClicked: confirmClear.open()
            QQC2.DialogButtonBox.buttonRole: QQC2.DialogButtonBox.ResetRole
        }
        QQC2.Button {
            icon.name: "dialog-close"
            text: i18nc("@action:button", "Закрыть")
            onClicked: dialog.close()
            QQC2.DialogButtonBox.buttonRole: QQC2.DialogButtonBox.RejectRole
        }
    }

    ListView {
        id: list
        clip: true
        implicitHeight: Kirigami.Units.gridUnit * 20
        model: {
            // Поиск по закладкам — среди закладок, по истории — среди истории.
            if (!dialog.searching)
                return dialog.sourceModel;
            return dialog.sourceModel.search(search.text, 200);
        }

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: list.count === 0
            icon.name: dialog.page === 0 ? "bookmarks" : "view-history"
            text: dialog.searching ? i18nc("@info:placeholder", "Ничего не найдено")
                : dialog.page === 0 ? i18nc("@info:placeholder", "Закладок пока нет")
                : i18nc("@info:placeholder", "История пуста")
            explanation: !dialog.searching && dialog.page === 0
                ? i18nc("@info:placeholder", "Нажмите звёздочку в адресной строке или Ctrl+D, чтобы добавить страницу.")
                : ""
        }

        delegate: QQC2.ItemDelegate {
            id: row
            required property var model
            required property int index
            readonly property url entryUrl: dialog.searching ? model.modelData.url : model.url
            readonly property string entryTitle: dialog.searching ? model.modelData.title : model.title

            width: ListView.view.width
            onClicked: {
                dialog.appWindow.requestTab(entryUrl, false, dialog.appWindow.currentTabIndex());
                dialog.close();
            }

            contentItem: RowLayout {
                spacing: Kirigami.Units.smallSpacing
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: row.entryTitle || UrlUtils.displayString(row.entryUrl)
                        elide: Text.ElideRight
                    }
                    QQC2.Label {
                        Layout.fillWidth: true
                        text: UrlUtils.displayString(row.entryUrl)
                        font: Kirigami.Theme.smallFont
                        opacity: 0.7
                        elide: Text.ElideMiddle
                    }
                }
                QQC2.ToolButton {
                    visible: !dialog.searching
                    icon.name: "edit-delete-remove"
                    text: dialog.page === 0 ? i18nc("@action:button", "Удалить закладку") : i18nc("@action:button", "Удалить из истории")
                    display: QQC2.AbstractButton.IconOnly
                    onClicked: dialog.sourceModel.remove(row.index)
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
            }
        }
    }

    Kirigami.PromptDialog {
        id: confirmClear
        title: i18nc("@title:window", "Очистить историю?")
        subtitle: i18nc("@info", "Все записи истории посещений будут удалены. Закладки останутся.")
        standardButtons: Kirigami.Dialog.NoButton
        customFooterActions: [
            Kirigami.Action {
                icon.name: "edit-clear-history"
                text: i18nc("@action:button", "Очистить")
                onTriggered: {
                    History.clear();
                    confirmClear.close();
                }
            },
            Kirigami.Action {
                icon.name: "dialog-cancel"
                text: i18nc("@action:button", "Отмена")
                onTriggered: confirmClear.close()
            }
        ]
    }
}
