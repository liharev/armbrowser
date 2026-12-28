// SPDX-License-Identifier: GPL-3.0-or-later
import QtCore
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Pdf
import org.kde.kirigami as Kirigami
import org.armbrowser

// Окно просмотра PDF, который сайт хотел показать или напечатать
// (движок WPE не показывает PDF сам). Как встроенный просмотр в Firefox:
// листание, масштаб, печать и сохранение копии.
Kirigami.ApplicationWindow {
    id: viewer

    required property string path
    property string documentTitle
    // PDF пришёл в скрытый фрейм для печати: сразу открыть диалог печати.
    property bool printNow: false

    readonly property url source: "file://" + path

    title: i18nc("@title:window %1 document title", "%1 — ARM Browser", documentTitle || i18nc("@title", "Документ PDF"))
    width: Kirigami.Units.gridUnit * 48
    height: Kirigami.Units.gridUnit * 40
    minimumWidth: Kirigami.Units.gridUnit * 20
    minimumHeight: Kirigami.Units.gridUnit * 16

    onClosing: destroy()

    function printDocument() {
        Printing.printPdf(viewer.path, viewer.documentTitle, viewer);
    }

    PdfDocument {
        id: document
        source: viewer.source
    }

    pageStack.globalToolBar.style: Kirigami.ApplicationHeaderStyle.ToolBar
    pageStack.initialPage: Kirigami.Page {
        title: viewer.documentTitle
        padding: 0

        actions: [
            Kirigami.Action {
                icon.name: "document-print"
                text: i18nc("@action:button", "Печать…")
                shortcut: StandardKey.Print
                onTriggered: viewer.printDocument()
            },
            Kirigami.Action {
                icon.name: "document-save-as"
                text: i18nc("@action:button", "Сохранить как…")
                shortcut: StandardKey.SaveAs
                onTriggered: saveDialog.open()
            },
            Kirigami.Action {
                icon.name: "zoom-out"
                text: i18nc("@action:button", "Уменьшить")
                displayHint: Kirigami.DisplayHint.IconOnly
                shortcut: StandardKey.ZoomOut
                onTriggered: pages.renderScale = Math.max(0.25, pages.renderScale / 1.2)
            },
            Kirigami.Action {
                icon.name: "zoom-in"
                text: i18nc("@action:button", "Увеличить")
                displayHint: Kirigami.DisplayHint.IconOnly
                shortcut: StandardKey.ZoomIn
                onTriggered: pages.renderScale = Math.min(5, pages.renderScale * 1.2)
            },
            Kirigami.Action {
                icon.name: "zoom-fit-width"
                text: i18nc("@action:button", "По ширине окна")
                displayHint: Kirigami.DisplayHint.IconOnly
                onTriggered: pages.scaleToWidth(pages.width, pages.height)
            },
            Kirigami.Action {
                icon.name: "document-open"
                text: i18nc("@action:button", "Открыть в другой программе")
                displayHint: Kirigami.DisplayHint.AlwaysHide
                onTriggered: Qt.openUrlExternally(viewer.source)
            }
        ]

        PdfMultiPageView {
            id: pages
            anchors.fill: parent
            document: document
        }

        Kirigami.PlaceholderMessage {
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: document.status === PdfDocument.Error
            icon.name: "dialog-error"
            text: i18nc("@info", "Не удалось открыть документ")
            helpfulAction: Kirigami.Action {
                icon.name: "document-open"
                text: i18nc("@action:button", "Открыть в другой программе")
                onTriggered: Qt.openUrlExternally(viewer.source)
            }
        }
    }

    FileDialog {
        id: saveDialog
        fileMode: FileDialog.SaveFile
        currentFile: StandardPaths.writableLocation(StandardPaths.DownloadLocation) + "/" + (viewer.documentTitle || "document") + ".pdf"
        nameFilters: [i18nc("@item:inlistbox", "Документы PDF (*.pdf)")]
        onAccepted: Printing.copyFile(viewer.path, selectedFile)
    }

    Component.onCompleted: {
        if (printNow)
            Qt.callLater(viewer.printDocument);
    }
}
