// SPDX-License-Identifier: GPL-3.0-or-later
//
// Кнопка загрузок: появляется в панели после первой загрузки сеанса,
// показывает общий прогресс и открывает список загрузок.
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

QQC2.ToolButton {
    id: button

    // Появляется после первой загрузки (список хранится между запусками)
    // и на время, пока открыт список.
    visible: Downloads.count > 0 || list.visible

    function openList() {
        list.open();
    }
    icon.name: Downloads.activeCount > 0 ? "download" : "folder-download"
    text: Downloads.activeCount > 0
          ? i18nc("@action:button %1 is number of active downloads", "Загрузки (%1)", Downloads.activeCount)
          : i18nc("@action:button", "Загрузки")
    display: QQC2.AbstractButton.IconOnly
    down: list.visible
    onClicked: list.visible ? list.close() : list.open()

    QQC2.ToolTip.text: text
    QQC2.ToolTip.visible: hovered && !list.visible
    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay

    function formatBytes(bytes) {
        return Qt.locale().formattedDataSize(Math.max(0, Math.round(Number(bytes) || 0)), 1, Locale.DataSizeTraditionalFormat);
    }

    // Новая загрузка: список открывается сам, чтобы было видно, куда она пошла.
    Connections {
        target: Downloads
        function onStarted() {
            list.open();
        }
    }

    // Общий прогресс активных загрузок полосой под значком.
    Rectangle {
        visible: Downloads.activeCount > 0
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.smallSpacing
        height: Math.round(Kirigami.Units.smallSpacing / 2) + 1
        radius: height / 2
        color: Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, 0.15)
        Rectangle {
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            width: parent.width * Downloads.progress
            radius: parent.radius
            color: Kirigami.Theme.highlightColor
        }
    }

    QQC2.Popup {
        id: list
        y: button.height
        x: button.width - width
        width: Kirigami.Units.gridUnit * 22
        padding: Kirigami.Units.largeSpacing
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.mediumSpacing

            Kirigami.Heading {
                level: 4
                text: i18nc("@title", "Загрузки")
            }

            QQC2.Label {
                visible: Downloads.count === 0
                Layout.fillWidth: true
                text: i18nc("@info:placeholder", "Загрузок пока нет. Скачанные файлы появятся здесь и в папке «Загрузки».")
                wrapMode: Text.Wrap
                opacity: 0.7
            }

            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, Kirigami.Units.gridUnit * 16)
                clip: true
                model: Downloads
                QQC2.ScrollBar.vertical: QQC2.ScrollBar {}

                delegate: QQC2.ItemDelegate {
                    id: row
                    required property int index
                    required property string fileName
                    required property int downloadState
                    required property real progress
                    required property real received
                    required property real total
                    required property string error

                    width: ListView.view.width
                    onClicked: Downloads.open(index)

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.smallSpacing

                        Kirigami.Icon {
                            Layout.preferredWidth: Kirigami.Units.iconSizes.medium
                            Layout.preferredHeight: Kirigami.Units.iconSizes.medium
                            source: row.downloadState === Downloads.Failed ? "dialog-error"
                                  : row.downloadState === Downloads.Cancelled ? "dialog-cancel"
                                  : "application-octet-stream"
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Math.round(Kirigami.Units.smallSpacing / 2)
                            QQC2.Label {
                                Layout.fillWidth: true
                                text: row.fileName
                                elide: Text.ElideMiddle
                            }
                            QQC2.ProgressBar {
                                Layout.fillWidth: true
                                visible: row.downloadState === Downloads.InProgress
                                value: row.progress
                                indeterminate: row.total <= 0
                            }
                            QQC2.Label {
                                Layout.fillWidth: true
                                font: Kirigami.Theme.smallFont
                                opacity: 0.7
                                elide: Text.ElideRight
                                text: row.downloadState === Downloads.InProgress
                                      ? (row.total > 0 ? i18nc("@info:status %1 of %2", "%1 из %2", button.formatBytes(row.received), button.formatBytes(row.total))
                                                       : button.formatBytes(row.received))
                                      : row.downloadState === Downloads.Finished ? button.formatBytes(row.received)
                                      : row.downloadState === Downloads.Cancelled ? i18nc("@info:status", "Отменено")
                                      : i18nc("@info:status %1 is error", "Ошибка: %1", row.error)
                            }
                        }
                        QQC2.ToolButton {
                            visible: row.downloadState === Downloads.InProgress
                            icon.name: "dialog-cancel"
                            text: i18nc("@action:button", "Отменить загрузку")
                            display: QQC2.AbstractButton.IconOnly
                            onClicked: Downloads.cancel(row.index)
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        }
                        QQC2.ToolButton {
                            visible: row.downloadState === Downloads.Finished
                            icon.name: "document-open-folder"
                            text: i18nc("@action:button", "Показать в папке")
                            display: QQC2.AbstractButton.IconOnly
                            onClicked: Downloads.openFolder(row.index)
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        }
                        QQC2.ToolButton {
                            visible: row.downloadState !== Downloads.InProgress
                            icon.name: "edit-delete-remove"
                            text: i18nc("@action:button", "Убрать из списка")
                            display: QQC2.AbstractButton.IconOnly
                            onClicked: Downloads.remove(row.index)
                            QQC2.ToolTip.text: text
                            QQC2.ToolTip.visible: hovered
                            QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                        }
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                QQC2.Button {
                    icon.name: "folder-download"
                    text: i18nc("@action:button", "Открыть папку загрузок")
                    onClicked: Downloads.openDownloadsFolder()
                }
                Item { Layout.fillWidth: true }
            QQC2.Button {
                Layout.alignment: Qt.AlignRight
                visible: Downloads.count > Downloads.activeCount
                icon.name: "edit-clear-history"
                text: i18nc("@action:button", "Очистить список")
                onClicked: Downloads.clearInactive()
            }
            }
        }
    }
}
