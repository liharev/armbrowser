// SPDX-License-Identifier: GPL-3.0-or-later
//
// Края окна без системной рамки: изменение размера мышью через
// startSystemResize (окно двигает и масштабирует сам KWin).
import QtQuick
import QtQuick.Window

Item {
    id: edges

    required property var appWindow
    property int thickness: 6

    anchors.fill: parent
    z: 1000

    component Edge: MouseArea {
        required property int edgeFlags
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        onPressed: edges.appWindow.startSystemResize(edgeFlags)
    }

    Edge { edgeFlags: Qt.LeftEdge; cursorShape: Qt.SizeHorCursor
        x: 0; y: edges.thickness; width: edges.thickness; height: parent.height - 2 * edges.thickness }
    Edge { edgeFlags: Qt.RightEdge; cursorShape: Qt.SizeHorCursor
        x: parent.width - edges.thickness; y: edges.thickness; width: edges.thickness; height: parent.height - 2 * edges.thickness }
    Edge { edgeFlags: Qt.TopEdge; cursorShape: Qt.SizeVerCursor
        x: edges.thickness; y: 0; width: parent.width - 2 * edges.thickness; height: edges.thickness }
    Edge { edgeFlags: Qt.BottomEdge; cursorShape: Qt.SizeVerCursor
        x: edges.thickness; y: parent.height - edges.thickness; width: parent.width - 2 * edges.thickness; height: edges.thickness }
    Edge { edgeFlags: Qt.TopEdge | Qt.LeftEdge; cursorShape: Qt.SizeFDiagCursor
        x: 0; y: 0; width: edges.thickness * 2; height: edges.thickness * 2 }
    Edge { edgeFlags: Qt.TopEdge | Qt.RightEdge; cursorShape: Qt.SizeBDiagCursor
        x: parent.width - edges.thickness * 2; y: 0; width: edges.thickness * 2; height: edges.thickness * 2 }
    Edge { edgeFlags: Qt.BottomEdge | Qt.LeftEdge; cursorShape: Qt.SizeBDiagCursor
        x: 0; y: parent.height - edges.thickness * 2; width: edges.thickness * 2; height: edges.thickness * 2 }
    Edge { edgeFlags: Qt.BottomEdge | Qt.RightEdge; cursorShape: Qt.SizeFDiagCursor
        x: parent.width - edges.thickness * 2; y: parent.height - edges.thickness * 2; width: edges.thickness * 2; height: edges.thickness * 2 }
}
