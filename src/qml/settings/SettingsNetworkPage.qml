// SPDX-License-Identifier: GPL-3.0-or-later
//
// Настройки: как браузер представляется сайтам, прокси.
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.armbrowser

FormCard.FormCardPage {
    title: i18nc("@title", "Сеть")

    FormCard.FormHeader {
        title: i18nc("@title:group", "Идентификация")
    }
    FormCard.FormCard {
        FormCard.FormComboBoxDelegate {
            text: i18nc("@label:listbox", "Представляться как")
            description: i18nc("@info", "Для всех сайтов, кроме перечисленных в «Представлении для сайтов». Действует на страницы после их перезагрузки.")
            textRole: "text"
            valueRole: "value"
            model: [
                { text: i18nc("@item:inlistbox browser", "WebKit на Linux (рекомендуется: как есть)"), value: NetworkSettings.WebKitLinux },
                { text: i18nc("@item:inlistbox browser", "Safari на macOS"), value: NetworkSettings.Safari },
                { text: "Google Chrome", value: NetworkSettings.Chrome },
                { text: "Mozilla Firefox", value: NetworkSettings.Firefox },
                { text: i18nc("@item:inlistbox browser", "Яндекс Браузер"), value: NetworkSettings.Yandex },
                { text: "Opera", value: NetworkSettings.Opera },
                { text: i18nc("@item:inlistbox", "Своя строка"), value: NetworkSettings.CustomIdentity },
            ]
            Component.onCompleted: currentIndex = indexOfValue(NetworkSettings.identity)
            onActivated: NetworkSettings.identity = currentValue
        }
        FormCard.FormDelegateSeparator { visible: customAgent.visible }
        FormCard.FormTextFieldDelegate {
            id: customAgent
            visible: NetworkSettings.identity === NetworkSettings.CustomIdentity
            label: i18nc("@label:textbox", "User-Agent")
            text: NetworkSettings.customUserAgent
            onEditingFinished: NetworkSettings.customUserAgent = text
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Прокси")
    }
    FormCard.FormCard {
        FormCard.FormComboBoxDelegate {
            text: i18nc("@label:listbox", "Прокси")
            description: i18nc("@info %1 proxy address", "Сейчас: %1", NetworkSettings.effectiveProxy || i18nc("@info", "напрямую"))
            model: [
                i18nc("@item:inlistbox", "Системный прокси KDE"),
                i18nc("@item:inlistbox", "Без прокси"),
                i18nc("@item:inlistbox", "Указать вручную"),
            ]
            currentIndex: NetworkSettings.mode
            onActivated: index => NetworkSettings.mode = index
        }
        FormCard.FormDelegateSeparator { visible: customProxy.visible }
        FormCard.FormTextFieldDelegate {
            id: customProxy
            visible: NetworkSettings.mode === NetworkSettings.Custom
            label: i18nc("@label:textbox", "Адрес прокси")
            placeholderText: "socks5://127.0.0.1:10808"
            text: NetworkSettings.customProxy
            onEditingFinished: NetworkSettings.customProxy = text
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextAreaDelegate {
            label: i18nc("@label:textbox", "Сайты без прокси")
            placeholderText: "ozon.ru"
            text: NetworkSettings.directHosts.join("\n")
            onEditingFinished: NetworkSettings.directHosts = text.split("\n")
        }
    }
    FormCard.FormSectionText {
        text: i18nc("@info", "Сайты из этого списка, по одному в строке, открываются напрямую, мимо VPN, вместе с поддоменами. Это нужно магазинам и банкам, которые не пускают с адресов VPN.")
    }
}
