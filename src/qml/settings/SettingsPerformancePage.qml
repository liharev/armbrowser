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
            visible: Resources.littleCoresAvailable === 0
            label: i18nc("@label:spinbox", "Ядер процессора")
            from: 1
            to: Math.max(1, Resources.bigCoresAvailable)
            value: Resources.cpuCores
            onValueChanged: if (value !== Resources.cpuCores) Resources.cpuCores = value
        }
        FormCard.FormSpinBoxDelegate {
            visible: Resources.littleCoresAvailable > 0
            label: i18nc("@label:spinbox", "Быстрых ядер")
            from: 1
            to: Math.max(1, Resources.bigCoresAvailable)
            value: Resources.bigCores
            textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 cores %2 available", "%1 из %2", v, Resources.bigCoresAvailable)
            valueFromText: (text, locale) => parseInt(text)
            onValueChanged: if (value !== Resources.bigCores) Resources.bigCores = value
        }
        FormCard.FormDelegateSeparator { visible: Resources.littleCoresAvailable > 0 }
        FormCard.FormSpinBoxDelegate {
            visible: Resources.littleCoresAvailable > 0
            label: i18nc("@label:spinbox", "Медленных ядер")
            from: 1
            to: Math.max(1, Resources.littleCoresAvailable)
            value: Resources.littleCores
            textFromValue: (v, locale) => i18nc("@item:valuesuffix %1 cores %2 available", "%1 из %2", v, Resources.littleCoresAvailable)
            valueFromText: (text, locale) => parseInt(text)
            onValueChanged: if (value !== Resources.littleCores) Resources.littleCores = value
        }
    }
    FormCard.FormSectionText {
        visible: Resources.littleCoresAvailable > 0
        text: i18nc("@info", "Открытая вкладка и интерфейс работают на быстрых ядрах, фоновые вкладки — на медленных, вкладки со звуком и звонками — на тех и других.")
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
