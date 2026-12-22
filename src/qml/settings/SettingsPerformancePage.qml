// SPDX-License-Identifier: GPL-3.0-or-later
//
// Настройки: бюджет памяти и процессора, усыпление фоновых вкладок.
import QtQuick
import QtQuick.Controls as QQC2
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.armbrowser

FormCard.FormCardPage {
    title: i18nc("@title", "Производительность")

    FormCard.FormHeader {
        title: i18nc("@title:group", "Ресурсы")
    }
    FormCard.FormCard {
        FormCard.FormSpinBoxDelegate {
            label: i18nc("@label:spinbox", "Предел памяти")
            from: 10
            to: 80
            stepSize: 5
            value: Resources.memoryBudgetPercent
            textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 percent of RAM %2 size", "%1 % ОЗУ (%2)", v,
                Qt.locale().formattedDataSize(Resources.memoryCap * v / Math.max(1, Resources.memoryBudgetPercent), 1, Locale.DataSizeTraditionalFormat))
            valueFromText: (text, locale) => parseInt(text)
            onValueChanged: if (value !== Resources.memoryBudgetPercent) Resources.memoryBudgetPercent = value
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormSpinBoxDelegate {
            label: i18nc("@label:spinbox", "Ядер процессора")
            from: 1
            to: 8
            value: Resources.cpuCores
            onValueChanged: if (value !== Resources.cpuCores) Resources.cpuCores = value
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Фоновые вкладки")
    }
    FormCard.FormCard {
        FormCard.FormSpinBoxDelegate {
            label: i18nc("@label:spinbox", "Замораживать через")
            from: 1
            to: 240
            value: Resources.freezeAfterMinutes
            textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 is minutes", "%1 мин", v)
            valueFromText: (text, locale) => parseInt(text)
            onValueChanged: if (value !== Resources.freezeAfterMinutes) Resources.freezeAfterMinutes = value
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormSpinBoxDelegate {
            label: i18nc("@label:spinbox", "Выгружать через")
            from: 2
            to: 1440
            stepSize: 5
            value: Resources.unloadAfterMinutes
            textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 is minutes", "%1 мин", v)
            valueFromText: (text, locale) => parseInt(text)
            onValueChanged: if (value !== Resources.unloadAfterMinutes) Resources.unloadAfterMinutes = value
        }
    }
    FormCard.FormSectionText {
        text: i18nc("@info", "Замороженная вкладка не тратит процессор, но держит память. Выгруженная освобождает память и загружается заново, когда её открывают. Не усыпляются вкладки со звуком, камерой или микрофоном и сайты с отметкой «Не усыплять этот сайт» в меню.")
    }
}
