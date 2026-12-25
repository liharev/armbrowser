// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard
import org.armbrowser

// Предупреждение об ошибке сертификата вместо страницы — по HIG KDE:
// стандартное сообщение-заглушка (PlaceholderMessage) с безопасным действием
// «Вернуться назад»; подробности и рискованное действие «Открыть сайт» скрыты
// за «Подробнее» и оформлены карточкой FormCard, как в Параметрах системы.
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

    // Щелчки и прокрутка не уходят в пустую страницу под предупреждением.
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
            // Высота — от всего предупреждения: availableHeight области
            // прокрутки сам зависит от высоты содержимого (полоса прокрутки).
            implicitHeight: Math.max(warning.height - scroll.topPadding - scroll.bottomPadding,
                                     content.implicitHeight + Kirigami.Units.gridUnit * 4)

            ColumnLayout {
                id: content
                anchors.centerIn: parent
                // Ширина — от всего предупреждения, а не от области прокрутки.
                width: Math.min(warning.width - Kirigami.Units.gridUnit * 4, Kirigami.Units.gridUnit * 30)
                spacing: Kirigami.Units.largeSpacing

                Kirigami.PlaceholderMessage {
                    Layout.fillWidth: true
                    type: Kirigami.PlaceholderMessage.Type.Actionable
                    icon.name: "security-low"
                    text: i18nc("@title", "Соединение не защищено")
                    explanation: {
                        const host = warning.error.host || "";
                        const main = i18nc("@info %1 host", "Не удалось подтвердить, что это настоящий сайт %1. Пароли и другие данные, которые вы введёте, могут перехватить.", host);
                        return warning.error.russianRoot === true
                            ? main + "\n\n" + i18nc("@info", "Сертификат сайта выдан Минцифры России. Этого центра сертификации нет в стандартном списке доверенных.")
                            : main;
                    }
                    helpfulAction: Kirigami.Action {
                        icon.name: warning.view && warning.view.canGoBack ? "go-previous" : (warning.canCloseTab ? "tab-close" : "go-home")
                        text: warning.view && warning.view.canGoBack ? i18nc("@action:button", "Вернуться назад")
                              : warning.canCloseTab ? i18nc("@action:button", "Закрыть вкладку")
                              : i18nc("@action:button", "Открыть пустую страницу")
                        onTriggered: warning.goBack()
                    }
                }

                QQC2.Button {
                    Layout.alignment: Qt.AlignHCenter
                    flat: true
                    icon.name: warning.expanded ? "arrow-up" : "arrow-down"
                    text: warning.expanded ? i18nc("@action:button", "Скрыть подробности") : i18nc("@action:button", "Подробнее")
                    onClicked: warning.expanded = !warning.expanded
                }

                FormCard.FormCard {
                    Layout.fillWidth: true
                    maximumWidth: content.width
                    visible: warning.expanded

                    FormCard.FormTextDelegate {
                        icon.name: "dialog-warning"
                        text: i18nc("@label", "Причина")
                        description: (warning.error.problems || []).join("\n")
                    }
                    FormCard.FormDelegateSeparator {}
                    FormCard.FormTextDelegate {
                        text: i18nc("@label", "Выдан для")
                        description: warning.error.subject || ""
                    }
                    FormCard.FormDelegateSeparator {}
                    FormCard.FormTextDelegate {
                        text: i18nc("@label", "Кем выдан")
                        description: warning.error.issuer || ""
                    }
                    FormCard.FormDelegateSeparator {
                        visible: !!warning.error.validFrom
                    }
                    FormCard.FormTextDelegate {
                        visible: !!warning.error.validFrom
                        text: i18nc("@label", "Срок действия")
                        description: i18nc("@info %1 from %2 to", "с %1 по %2", warning.error.validFrom || "", warning.error.validTo || "")
                    }
                    FormCard.FormDelegateSeparator {}
                    FormCard.FormButtonDelegate {
                        icon.name: "security-low"
                        text: i18nc("@action:button", "Открыть сайт, несмотря на риск")
                        description: i18nc("@info", "Исключение действует до закрытия браузера")
                        onClicked: warning.view && warning.view.proceedDespiteCertificate()
                    }
                }
            }
        }
    }
}
