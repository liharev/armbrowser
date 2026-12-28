// SPDX-License-Identifier: GPL-3.0-or-later
//
// Настройки: как представляться отдельным сайтам — браузер, тип устройства,
// операционная система. Встроенные правила (Документы, Telegram) — здесь же.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.armbrowser

FormCard.FormCardPage {
    id: page
    title: i18nc("@title", "Представление для сайтов")

    FormCard.FormHeader {
        title: i18nc("@title:group", "Сайты с особым представлением")
    }
    FormCard.FormCard {
        FormCard.FormTextDelegate {
            text: i18nc("@info", "Остальным сайтам браузер представляется так, как выбрано в разделе «Сеть». Правило действует на сайт и его поддомены после перезагрузки страницы.")
            textItem.wrapMode: Text.WordWrap
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormPlaceholderMessageDelegate {
            visible: SiteIdentity.rules.length === 0
            text: i18nc("@info:placeholder", "Особых правил нет")
        }
        Repeater {
            model: SiteIdentity.rules
            delegate: FormCard.FormTextDelegate {
                required property var modelData
                text: modelData.builtin ? i18nc("@info %1 site", "%1 (встроенное)", modelData.host) : modelData.host
                description: modelData.summary
                trailing: RowLayout {
                    spacing: Kirigami.Units.smallSpacing
                    QQC2.ToolButton {
                        icon.name: "document-edit"
                        text: i18nc("@action:button", "Изменить")
                        display: QQC2.AbstractButton.IconOnly
                        onClicked: editor.openFor(modelData)
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                    QQC2.ToolButton {
                        icon.name: "edit-delete-remove"
                        text: i18nc("@action:button", "Удалить правило")
                        display: QQC2.AbstractButton.IconOnly
                        onClicked: SiteIdentity.removeRule(modelData.host)
                        QQC2.ToolTip.text: text
                        QQC2.ToolTip.visible: hovered
                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                    }
                }
            }
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            icon.name: "list-add"
            text: i18nc("@action:button", "Добавить сайт…")
            onClicked: editor.openFor(null)
        }
        FormCard.FormButtonDelegate {
            visible: SiteIdentity.builtinsChanged
            icon.name: "edit-reset"
            text: i18nc("@action:button", "Вернуть встроенные правила")
            onClicked: SiteIdentity.restoreBuiltins()
        }
    }

    Kirigami.Dialog {
        id: editor
        // Kirigami.Dialog по умолчанию открывается в главном окне приложения,
        // а нужно — в окне настроек, где находится эта страница.
        parent: page.QQC2.Overlay.overlay
        property bool editing: false
        title: editing ? i18nc("@title:window", "Представление сайта") : i18nc("@title:window", "Добавить сайт")
        standardButtons: Kirigami.Dialog.Save | Kirigami.Dialog.Cancel
        padding: Kirigami.Units.largeSpacing
        preferredWidth: Kirigami.Units.gridUnit * 28

        readonly property string host: SiteIdentity.normalizeHost(hostField.text)
        readonly property int browser: browserBox.currentValue ?? SiteIdentity.WebKit
        readonly property int device: deviceBox.currentValue ?? SiteIdentity.Desktop
        readonly property int system: systemBox.currentValue ?? SiteIdentity.Linux

        function openFor(rule) {
            editing = rule !== null;
            hostField.text = rule ? rule.host : "";
            browserBox.currentIndex = browserBox.indexOfValue(rule ? rule.browser : SiteIdentity.Chrome);
            deviceBox.currentIndex = deviceBox.indexOfValue(rule ? rule.device : SiteIdentity.Desktop);
            systemBox.currentIndex = systemBox.indexOfValue(rule ? rule.system : SiteIdentity.Linux);
            open();
            if (!editing)
                hostField.forceActiveFocus();
        }

        onAccepted: SiteIdentity.setRule(host, browser, device, system)
        Component.onCompleted: standardButton(Kirigami.Dialog.Save).enabled = Qt.binding(() => editor.host !== "")

        Kirigami.FormLayout {
            QQC2.TextField {
                id: hostField
                Kirigami.FormData.label: i18nc("@label:textbox", "Сайт:")
                placeholderText: i18nc("@info:placeholder", "например, example.ru")
                readOnly: editor.editing
                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
            }
            QQC2.Label {
                visible: editor.host !== "" && editor.host !== hostField.text.trim().toLowerCase()
                Kirigami.FormData.label: ""
                text: i18nc("@info %1 site", "Будет сохранено как %1", editor.host)
                font: Kirigami.Theme.smallFont
                opacity: 0.8
            }
            QQC2.ComboBox {
                id: browserBox
                Kirigami.FormData.label: i18nc("@label:listbox", "Браузер:")
                textRole: "text"
                valueRole: "value"
                model: [
                    { text: i18nc("@item:inlistbox", "WebKit (как есть)"), value: SiteIdentity.WebKit },
                    { text: "Safari", value: SiteIdentity.Safari },
                    { text: "Google Chrome", value: SiteIdentity.Chrome },
                    { text: "Mozilla Firefox", value: SiteIdentity.Firefox },
                    { text: i18nc("@item:inlistbox", "Яндекс Браузер"), value: SiteIdentity.Yandex },
                ]
            }
            QQC2.ComboBox {
                id: deviceBox
                Kirigami.FormData.label: i18nc("@label:listbox", "Устройство:")
                textRole: "text"
                valueRole: "value"
                model: [
                    { text: i18nc("@item:inlistbox", "Компьютер"), value: SiteIdentity.Desktop },
                    { text: i18nc("@item:inlistbox", "Планшет"), value: SiteIdentity.Tablet },
                    { text: i18nc("@item:inlistbox", "Телефон"), value: SiteIdentity.Phone },
                ]
            }
            QQC2.ComboBox {
                id: systemBox
                Kirigami.FormData.label: i18nc("@label:listbox", "Система:")
                textRole: "text"
                valueRole: "value"
                model: editor.device === SiteIdentity.Desktop
                    ? [
                        { text: "Linux", value: SiteIdentity.Linux },
                        { text: "Windows", value: SiteIdentity.Windows },
                        { text: "macOS", value: SiteIdentity.MacOS },
                    ]
                    : [
                        { text: "Android", value: SiteIdentity.Android },
                        { text: "iOS", value: SiteIdentity.IOS },
                    ]
                onModelChanged: if (currentIndex < 0) currentIndex = 0
            }
            QQC2.Label {
                Kirigami.FormData.label: i18nc("@label", "Строка браузера:")
                Layout.fillWidth: true
                Layout.maximumWidth: Kirigami.Units.gridUnit * 18
                wrapMode: Text.WrapAnywhere
                font: Kirigami.Theme.smallFont
                opacity: 0.8
                text: SiteIdentity.userAgentFor(editor.browser, editor.device, editor.system)
            }
        }
    }
}
