// SPDX-License-Identifier: GPL-3.0-or-later
//
// Сообщение, которое появляется вместо новой вкладки, если она не помещается
// в бюджет ресурсов браузера. Действия по HIG: сначала безопасное решение
// (освободить место), затем альтернативы; «Отмена» — кнопка закрытия.
import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

Kirigami.InlineMessage {
    id: message

    required property TabModel tabs

    // Ожидающий запрос: { url, background, afterIndex }.
    property var request: null
    property var check: ({})

    function formatBytes(bytes) {
        return Qt.locale().formattedDataSize(Math.max(0, Math.round(Number(bytes) || 0)), 0, Locale.DataSizeTraditionalFormat);
    }

    function ask(req, result) {
        request = req;
        check = result;
        visible = true;
    }

    function dismiss() {
        visible = false;
        request = null;
    }

    function openPending() {
        const req = request;
        dismiss();
        if (req)
            tabs.openTab(req.url, req.background, req.afterIndex);
    }

    visible: false
    type: Kirigami.MessageType.Warning
    showCloseButton: true
    position: Kirigami.InlineMessage.Position.Header
    onVisibleChanged: if (!visible) request = null

    text: {
        if (!request)
            return "";
        if (check.memoryPressure)
            return i18nc("@info", "Системе сейчас не хватает памяти: программы ждут, пока она освободится. Новая вкладка замедлит и уже открытые сайты, и другие приложения.");
        if (check.cpuSaturated && check.estimate <= check.available)
            return i18nc("@info", "Процессор, выделенный браузеру, полностью занят. Новая вкладка замедлит уже открытые сайты.");
        return i18nc("@info %1 estimate %2 free", "Новая вкладка не помещается в предел памяти браузера: сайту нужно около %1, свободно %2. Если открыть её, уже открытые сайты начнут работать медленнее.",
                     formatBytes(check.estimate), formatBytes(check.available));
    }

    actions: [
        Kirigami.Action {
            icon.name: "media-eject"
            text: i18nc("@action:button %1 is number of tabs", "Выгрузить давние вкладки (%1) и открыть", message.check.unloadCount || 0)
            visible: message.check.canFit === true
            onTriggered: {
                Resources.unloadToFit(message.check.estimate);
                message.openPending();
            }
        },
        Kirigami.Action {
            icon.name: "go-jump"
            text: i18nc("@action:button", "Открыть вместо текущей")
            visible: message.tabs.currentView !== null
            onTriggered: {
                const req = message.request;
                message.dismiss();
                if (req && message.tabs.currentView)
                    message.tabs.currentView.url = req.url;
            }
        },
        Kirigami.Action {
            icon.name: "tab-new"
            text: i18nc("@action:button", "Открыть всё равно")
            onTriggered: message.openPending()
        }
    ]
}
