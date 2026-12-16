// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

// Диалоги страницы: alert(), confirm(), prompt() и подтверждение ухода.
Kirigami.PromptDialog {
    id: dialog

    property ScriptDialogRequest request
    readonly property int kind: request ? request.kind : ScriptDialogRequest.Alert

    title: kind === ScriptDialogRequest.BeforeUnload
           ? i18nc("@title:dialog", "Покинуть страницу?")
           : i18nc("@title:dialog", "Сообщение страницы")
    subtitle: kind === ScriptDialogRequest.BeforeUnload
              ? i18nc("@info", "Введённые данные могут не сохраниться.")
              : (request ? request.message : "")
    closePolicy: QQC2.Popup.CloseOnEscape
    standardButtons: kind === ScriptDialogRequest.Alert
                     ? Kirigami.Dialog.Ok
                     : Kirigami.Dialog.Ok | Kirigami.Dialog.Cancel

    QQC2.TextField {
        id: input
        visible: dialog.kind === ScriptDialogRequest.Prompt
        text: dialog.request ? dialog.request.defaultText : ""
        Layout.fillWidth: true
        onAccepted: dialog.accept()
    }

    property bool finished: false
    onAccepted: {
        if (!finished && request) {
            finished = true;
            request.accept(input.text);
        }
    }
    onRejected: {
        if (!finished && request) {
            finished = true;
            request.reject();
        }
    }
    onClosed: {
        if (!finished && request) {
            finished = true;
            request.reject();
        }
        destroy();
    }
    Component.onCompleted: if (kind === ScriptDialogRequest.Prompt) input.forceActiveFocus()
}
