// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "webview/ArmWebView.h"

#include <QObject>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QPrinter;
class QQmlEngine;

// Печать.
//
// Страница: стандартный диалог печати (принтер, копии, страницы, двусторонняя
// печать, цвет), затем движок раскладывает страницу под выбранную бумагу и
// поля и отдаёт PDF (webkit_web_view_print_to_pdf, патч движка 0010), а PDF
// уходит в CUPS командой lp — с текстом в векторе, как из Okular.
// PDF от сайта (например, печать в Яндекс Документах) печатается так же.
class Printing : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // Движок умеет печатать (есть функции патча 0010).
    Q_PROPERTY(bool available READ isAvailable CONSTANT)

public:
    static Printing* instance();
    static Printing* create(QQmlEngine*, QJSEngine*);

    bool isAvailable() const;
    // Закончить запрос window.print(), ничего не печатая.
    static void finishPrintRequest(WebKitWebView* webView);

    // Напечатать страницу вкладки. domRequest — страница вызвала
    // window.print() и ждёт окончания (webkit_web_view_print_request_done).
    Q_INVOKABLE void printView(ArmWebView* view, bool domRequest = false);
    // Напечатать готовый PDF.
    Q_INVOKABLE void printPdf(const QString& path, const QString& title, QWindow* parent = nullptr);
    // Сохранить копию PDF (из окна просмотра).
    Q_INVOKABLE bool copyFile(const QString& from, const QUrl& to) const;

Q_SIGNALS:
    // Итог печати для всплывающего сообщения.
    void finished(const QString& message);

private:
    explicit Printing(QObject* parent = nullptr);
    bool runDialog(QPrinter& printer, QWindow* parent);
    void send(const QString& pdfPath, const QPrinter& printer, bool removeAfter);
};
