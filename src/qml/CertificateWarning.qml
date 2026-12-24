// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.armbrowser

// Предупреждение об ошибке сертификата вместо страницы — как в Firefox и
// Chrome: по умолчанию предлагается вернуться, а открыть сайт можно, раскрыв
// «Подробнее». Решение принимает пользователь.
Rectangle {
    id: warning

    property ArmWebView view: null
    // Можно ли закрыть вкладку, если возвращаться некуда.
    property bool canCloseTab: false
    signal closeTabRequested()

    readonly property var error: view ? view.certificateError : ({})
    readonly property bool shown: error !== undefined && error.url !== undefined
    property bool expanded: false

    visible: shown
    onErrorChanged: expanded = false
    onShownChanged: if (shown) Qt.callLater(() => backButton.forceActiveFocus())

    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false
    color: Kirigami.Theme.backgroundColor

    function goBack() {
        if (!view)
            return;
        if (view.canGoBack)
            view.goBack();
        else if (canCloseTab)
            closeTabRequested();
        else
            view.url = "about:blank";
    }

    // Щелчки и прокрутка не должны уходить в пустую страницу под предупреждением.
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
        onWheel: wheel => wheel.accepted = true
    }

    QQC2.ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth

        Item {
            width: scroll.availableWidth
            // Высота — от всего предупреждения: availableHeight области прокрутки
            // сам зависит от высоты содержимого (полоса прокрутки).
            implicitHeight: Math.max(warning.height - scroll.topPadding - scroll.bottomPadding,
                                     content.implicitHeight + Kirigami.Units.gridUnit * 4)

            ColumnLayout {
                id: content
                anchors.centerIn: parent
                // Ширина — от всего предупреждения, а не от области прокрутки:
                // иначе появление полосы прокрутки меняет ширину, а с ней высоту.
                width: Math.min(warning.width - Kirigami.Units.gridUnit * 4, Kirigami.Units.gridUnit * 32)
                spacing: Kirigami.Units.largeSpacing

                Kirigami.Icon {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: Kirigami.Units.iconSizes.huge
                    implicitHeight: Kirigami.Units.iconSizes.huge
                    source: "security-low"
                }

                Kirigami.Heading {
                    Layout.fillWidth: true
                    level: 1
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    text: i18nc("@title", "Соединение не защищено")
                }

                QQC2.Label {
                    Layout.fillWidth: true
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    textFormat: Text.StyledText
                    text: i18nc("@info %1 host", "Браузер не смог проверить, что подключается именно к сайту <b>%1</b>. Если соединение перехвачено, злоумышленники могут увидеть пароли, сообщения и данные карт.", warning.error.host || "")
                }

                Kirigami.InlineMessage {
                    Layout.fillWidth: true
                    visible: warning.error.russianRoot === true
                    type: Kirigami.MessageType.Information
                    text: i18nc("@info", "Сертификат сайта выдан Минцифры России. Этого центра сертификации нет в стандартном списке доверенных, поэтому сайт нельзя проверить. Такие сертификаты используют многие государственные сайты.")
                }

                RowLayout {
                    Layout.alignment: Qt.AlignHCenter
                    spacing: Kirigami.Units.largeSpacing

                    QQC2.Button {
                        id: backButton
                        icon.name: warning.view && warning.view.canGoBack ? "go-previous" : (warning.canCloseTab ? "tab-close" : "go-home")
                        text: warning.view && warning.view.canGoBack ? i18nc("@action:button", "Вернуться назад")
                              : warning.canCloseTab ? i18nc("@action:button", "Закрыть вкладку")
                              : i18nc("@action:button", "Открыть пустую страницу")
                        highlighted: true
                        onClicked: warning.goBack()
                        Keys.onReturnPressed: clicked()
                        Keys.onEnterPressed: clicked()
                    }
                    QQC2.Button {
                        icon.name: warning.expanded ? "arrow-up" : "arrow-down"
                        text: i18nc("@action:button", "Подробнее")
                        checkable: true
                        checked: warning.expanded
                        onToggled: warning.expanded = checked
                    }
                }

                Kirigami.Separator {
                    Layout.fillWidth: true
                    Layout.topMargin: Kirigami.Units.largeSpacing
                    visible: warning.expanded
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: warning.expanded
                    spacing: Kirigami.Units.smallSpacing

                    Repeater {
                        model: warning.error.problems || []
                        delegate: QQC2.Label {
                            required property string modelData
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            text: "• " + modelData
                        }
                    }
                }

                Kirigami.FormLayout {
                    Layout.fillWidth: true
                    visible: warning.expanded

                    QQC2.Label {
                        Kirigami.FormData.label: i18nc("@label", "Выдан для:")
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: warning.error.subject || ""
                    }
                    QQC2.Label {
                        Kirigami.FormData.label: i18nc("@label", "Кем выдан:")
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: warning.error.issuer || ""
                    }
                    QQC2.Label {
                        Kirigami.FormData.label: i18nc("@label", "Действует:")
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        visible: !!warning.error.validFrom
                        text: i18nc("@info %1 from %2 to", "с %1 по %2", warning.error.validFrom || "", warning.error.validTo || "")
                    }
                }

                QQC2.Label {
                    Layout.fillWidth: true
                    visible: warning.expanded
                    wrapMode: Text.WordWrap
                    text: i18nc("@info", "Если вы доверяете этому сайту, его можно открыть. Исключение действует до закрытия браузера.")
                }

                QQC2.Button {
                    Layout.alignment: Qt.AlignHCenter
                    visible: warning.expanded
                    icon.name: "security-low"
                    text: i18nc("@action:button", "Перейти на сайт (небезопасно)")
                    onClicked: warning.view && warning.view.proceedDespiteCertificate()
                }
            }
        }
    }
}
