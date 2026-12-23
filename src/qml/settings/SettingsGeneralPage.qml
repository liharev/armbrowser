// SPDX-License-Identifier: GPL-3.0-or-later
//
// Настройки: окно, поиск, браузер по умолчанию.
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.armbrowser

FormCard.FormCardPage {
    id: page

    // Каким окно запущено сейчас (вкладки в заголовке или нет).
    property bool appWindowFrameless: false

    title: i18nc("@title", "Общие")

    readonly property var searchEngines: [
        { name: "Google", url: "https://www.google.com/search?q=%s" },
        { name: i18nc("@item:inlistbox search engine", "Яндекс"), url: "https://yandex.ru/search/?text=%s" },
        { name: "Perplexity", url: "https://www.perplexity.ai/search?q=%s" },
        { name: "DuckDuckGo", url: "https://duckduckgo.com/?q=%s" },
        { name: "Bing", url: "https://www.bing.com/search?q=%s" },
        { name: "Startpage", url: "https://www.startpage.com/do/search?q=%s" },
    ]

    // Браузер по умолчанию могли сменить в «Параметрах системы».
    Component.onCompleted: AppSettings.refreshDefaultBrowser()

    FormCard.FormHeader {
        title: i18nc("@title:group", "Окно")
    }
    FormCard.FormCard {
        FormCard.FormSwitchDelegate {
            text: i18nc("@option:check", "Вкладки в заголовке окна")
            description: AppSettings.tabsInTitleBar !== page.appWindowFrameless
                ? i18nc("@info", "Изменение вступит в силу после перезапуска браузера.")
                : i18nc("@info", "Без системного заголовка, как в Firefox.")
            checked: AppSettings.tabsInTitleBar
            onToggled: AppSettings.tabsInTitleBar = checked
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormSwitchDelegate {
            text: i18nc("@option:check", "Панель закладок")
            description: i18nc("@info", "Ctrl+Shift+B")
            checked: AppSettings.showBookmarksBar
            onToggled: AppSettings.showBookmarksBar = checked
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Поиск")
    }
    FormCard.FormCard {
        FormCard.FormComboBoxDelegate {
            text: i18nc("@label:listbox", "Поисковая система")
            model: page.searchEngines
            textRole: "name"
            valueRole: "url"
            Component.onCompleted: currentIndex = Math.max(0, indexOfValue(UrlUtils.searchTemplate))
            onActivated: UrlUtils.searchTemplate = currentValue
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Браузер по умолчанию")
    }
    FormCard.FormCard {
        FormCard.FormTextDelegate {
            leading: Kirigami.Icon {
                source: AppSettings.defaultBrowser ? "checkmark" : "internet-web-browser"
                implicitWidth: Kirigami.Units.iconSizes.medium
                implicitHeight: Kirigami.Units.iconSizes.medium
            }
            text: AppSettings.defaultBrowser
                ? i18nc("@info", "ARM Browser — браузер по умолчанию")
                : i18nc("@info", "Ссылки открывает другой браузер")
            description: AppSettings.defaultBrowser
                ? i18nc("@info", "Ссылки из других программ открываются здесь новой вкладкой.")
                : i18nc("@info", "Ссылки из почты, мессенджеров и документов открываются не в ARM Browser.")
        }
        FormCard.FormDelegateSeparator { visible: !AppSettings.defaultBrowser }
        FormCard.FormButtonDelegate {
            visible: !AppSettings.defaultBrowser
            icon.name: "internet-web-browser"
            text: i18nc("@action:button", "Сделать браузером по умолчанию")
            onClicked: AppSettings.makeDefaultBrowser()
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "О программе")
    }
    FormCard.FormCard {
        FormCard.FormTextDelegate {
            text: i18nc("@label", "Версия ARM Browser")
            description: AppSettings.versionText
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextDelegate {
            text: i18nc("@label", "Движок")
            description: AppSettings.engineVersionText
        }
    }
}
