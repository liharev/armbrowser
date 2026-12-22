// SPDX-License-Identifier: GPL-3.0-or-later
//
// Настройки: сайты с особыми решениями (камера, микрофон, экран,
// автовоспроизведение, «Не усыплять»).
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.armbrowser

FormCard.FormCardPage {
    id: page
    title: i18nc("@title", "Сайты")

    function describe(value) {
        return value === 1 ? i18nc("@info permission", "разрешено")
             : value === 0 ? i18nc("@info permission", "запрещено")
             : "";
    }
    function summary(d) {
        const parts = [];
        if (d.camera >= 0)
            parts.push(i18nc("@info %1 state", "камера: %1", page.describe(d.camera)));
        if (d.microphone >= 0)
            parts.push(i18nc("@info %1 state", "микрофон: %1", page.describe(d.microphone)));
        if (d.display >= 0)
            parts.push(i18nc("@info %1 state", "экран: %1", page.describe(d.display)));
        if (d.autoplay === SitePermissions.AutoplayAllow)
            parts.push(i18nc("@info", "автовоспроизведение со звуком"));
        else if (d.autoplay === SitePermissions.AutoplayDeny)
            parts.push(i18nc("@info", "автовоспроизведение запрещено"));
        if (d.keepActive)
            parts.push(i18nc("@info", "не усыплять"));
        return parts.join(", ");
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Особые настройки сайтов")
    }
    FormCard.FormCard {
        FormCard.FormPlaceholderMessageDelegate {
            visible: SitePermissions.entries.length === 0
            text: i18nc("@info:placeholder", "Особых настроек нет")
            explanation: i18nc("@info", "Решения о камере, микрофоне, автовоспроизведении и «Не усыплять» появятся здесь.")
        }
        Repeater {
            model: SitePermissions.entries
            delegate: FormCard.FormTextDelegate {
                required property var modelData
                text: modelData.site.replace(/^https?:\/\//, "")
                description: page.summary(modelData)
                trailing: QQC2.ToolButton {
                    icon.name: "edit-delete-remove"
                    text: i18nc("@action:button", "Забыть настройки сайта")
                    display: QQC2.AbstractButton.IconOnly
                    onClicked: SitePermissions.forget(modelData.site)
                    QQC2.ToolTip.text: text
                    QQC2.ToolTip.visible: hovered
                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                }
            }
        }
    }
    FormCard.FormSectionText {
        text: i18nc("@info", "Меняются через меню браузера на открытом сайте: доступ — в полосе запроса, автовоспроизведение и «Не усыплять этот сайт» — в главном меню.")
    }
}
