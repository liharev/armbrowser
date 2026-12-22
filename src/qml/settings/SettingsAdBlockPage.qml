// SPDX-License-Identifier: GPL-3.0-or-later
//
// Настройки: блокировка рекламы, списки фильтров и сайты-исключения.
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.armbrowser

FormCard.FormCardPage {
    id: page
    title: i18nc("@title", "Блокировка рекламы")

    function formatDate(date) {
        return date && !isNaN(date.getTime())
            ? date.toLocaleString(Qt.locale(), Locale.ShortFormat)
            : i18nc("@info never updated", "никогда");
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Фильтр")
    }
    FormCard.FormCard {
        FormCard.FormSwitchDelegate {
            text: i18nc("@option:check", "Блокировать рекламу")
            description: {
                switch (AdBlock.status) {
                case AdBlock.Downloading:
                    return i18nc("@info:status", "Загрузка списков…");
                case AdBlock.Compiling:
                    return i18nc("@info:status", "Подготовка правил…");
                case AdBlock.Error:
                    return AdBlock.errorString;
                case AdBlock.Ready:
                    return i18nc("@info:status %1 rules %2 date", "%1 правил, обновлено %2",
                                 AdBlock.ruleCount.toLocaleString(Qt.locale(), "f", 0), page.formatDate(AdBlock.lastUpdate));
                default:
                    return i18nc("@info:status", "Не запущена");
                }
            }
            checked: AdBlock.enabled
            onToggled: AdBlock.enabled = checked
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            icon.name: "view-refresh"
            text: i18nc("@action:button", "Обновить списки")
            enabled: AdBlock.enabled && AdBlock.status !== AdBlock.Downloading && AdBlock.status !== AdBlock.Compiling
            onClicked: AdBlock.updateNow()
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextAreaDelegate {
            label: i18nc("@label:textbox", "Списки фильтров")
            text: AdBlock.sources.join("\n")
            onEditingFinished: {
                const list = text.split("\n").map(s => s.trim()).filter(s => s.length > 0);
                if (list.length > 0)
                    AdBlock.sources = list;
            }
        }
    }
    FormCard.FormSectionText {
        text: i18nc("@info", "Адреса списков в формате Adblock Plus, по одному в строке. Списки обновляются автоматически.")
    }

    FormCard.FormHeader {
        visible: AdBlock.allowedSites.length > 0
        title: i18nc("@title:group", "Сайты без блокировки")
    }
    FormCard.FormCard {
        visible: AdBlock.allowedSites.length > 0
        Repeater {
            model: AdBlock.allowedSites
            delegate: FormCard.FormTextDelegate {
                required property string modelData
                text: modelData
                trailing: QQC2.ToolButton {
                    icon.name: "list-remove"
                    text: i18nc("@action:button", "Блокировать снова")
                    display: QQC2.AbstractButton.IconOnly
                    onClicked: AdBlock.setSiteAllowed("https://" + modelData + "/", false)
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
            }
        }
    }
}
