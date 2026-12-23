// SPDX-License-Identifier: GPL-3.0-or-later
//
// Изменение закладки: название, адрес и значок. Значок — значок сайта или
// любой значок темы KDE / свой файл (стандартное окно выбора значков KDE).
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.iconthemes as KIconThemes
import org.armbrowser

Kirigami.Dialog {
    id: dialog

    property int bookmarkIndex: -1
    property url bookmarkUrl
    property string icon: ""

    function edit(index, url, title, icon) {
        bookmarkIndex = index;
        bookmarkUrl = url;
        titleField.text = title;
        urlField.text = url.toString();
        dialog.icon = icon;
        open();
        titleField.forceActiveFocus();
        titleField.selectAll();
    }

    function apply() {
        const url = UrlUtils.fromUserInput(urlField.text);
        if (url.toString() === "")
            return;
        Bookmarks.update(bookmarkIndex, titleField.text, url, dialog.icon);
        close();
    }

    title: i18nc("@title:window", "Изменить закладку")
    preferredWidth: Kirigami.Units.gridUnit * 26
    padding: Kirigami.Units.largeSpacing

    standardButtons: Kirigami.Dialog.Save | Kirigami.Dialog.Cancel
    onAccepted: apply()

    Kirigami.FormLayout {
        QQC2.TextField {
            id: titleField
            Kirigami.FormData.label: i18nc("@label:textbox", "Название:")
            Layout.fillWidth: true
            onAccepted: dialog.apply()
        }
        QQC2.TextField {
            id: urlField
            Kirigami.FormData.label: i18nc("@label:textbox", "Адрес:")
            Layout.fillWidth: true
            inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
            onAccepted: dialog.apply()
        }
        RowLayout {
            Kirigami.FormData.label: i18nc("@label", "Значок:")
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Icon {
                Layout.preferredWidth: Kirigami.Units.iconSizes.medium
                Layout.preferredHeight: Kirigami.Units.iconSizes.medium
                source: {
                    if (dialog.icon !== "")
                        return dialog.icon;
                    Favicons.revision;
                    const fav = Favicons.iconFor(dialog.bookmarkUrl);
                    return fav.toString() !== "" ? fav : "bookmarks";
                }
            }
            QQC2.Button {
                icon.name: "document-open"
                text: i18nc("@action:button", "Выбрать…")
                onClicked: iconDialog.open()
            }
            QQC2.Button {
                icon.name: "edit-undo"
                text: i18nc("@action:button", "Значок сайта")
                enabled: dialog.icon !== ""
                onClicked: dialog.icon = ""
            }
        }
    }

    KIconThemes.IconDialog {
        id: iconDialog
        title: i18nc("@title:window", "Значок закладки")
        iconSize: Kirigami.Units.iconSizes.small
        onAccepted: {
            if (iconName !== "")
                dialog.icon = iconName;
        }
    }
}
