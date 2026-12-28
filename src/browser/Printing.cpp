// SPDX-License-Identifier: GPL-3.0-or-later
#include "Printing.h"

#include "webview/ArmWebView.h"
#include "webview/GRef.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QLineEdit>
#include <QRegularExpression>
#include <QPageLayout>
#include <QPrintDialog>
#include <QPrinter>
#include <QProcess>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QUrl>

#include <dlfcn.h>
#include <memory>
#include <wpe/webkit.h>

namespace {

// Функции печати из патча движка 0010. Ищутся во время работы, чтобы
// браузер работал и со старым движком (тогда печать недоступна).
using PrintToPdfFn = void (*)(WebKitWebView*, double, double, double, double, double, double, GCancellable*, GAsyncReadyCallback, gpointer);
using PrintToPdfFinishFn = GBytes* (*)(WebKitWebView*, GAsyncResult*, GError**);
using PrintRequestDoneFn = void (*)(WebKitWebView*);

template<typename T>
T engineFunction(const char* name)
{
    return reinterpret_cast<T>(dlsym(RTLD_DEFAULT, name));
}

PrintToPdfFn printToPdf() { static auto f = engineFunction<PrintToPdfFn>("webkit_web_view_print_to_pdf"); return f; }
PrintToPdfFinishFn printToPdfFinish() { static auto f = engineFunction<PrintToPdfFinishFn>("webkit_web_view_print_to_pdf_finish"); return f; }
PrintRequestDoneFn printRequestDone() { static auto f = engineFunction<PrintRequestDoneFn>("webkit_web_view_print_request_done"); return f; }

void finishDomRequest(WebKitWebView* webView, bool domRequest)
{
    if (domRequest && webView && printRequestDone())
        printRequestDone()(webView);
}

QString spoolDir()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/print");
    QDir().mkpath(dir);
    return dir;
}

struct PageJob {
    GRef<WebKitWebView> webView;
    bool domRequest = false;
    std::unique_ptr<QPrinter> printer;
};

} // namespace

Printing* Printing::instance()
{
    static Printing* p = new Printing(QCoreApplication::instance());
    return p;
}

Printing* Printing::create(QQmlEngine*, QJSEngine*)
{
    auto* p = instance();
    QQmlEngine::setObjectOwnership(p, QQmlEngine::CppOwnership);
    return p;
}

Printing::Printing(QObject* parent)
    : QObject(parent)
{
}

void Printing::finishPrintRequest(WebKitWebView* webView)
{
    finishDomRequest(webView, true);
}

bool Printing::isAvailable() const
{
    return printToPdf() && printToPdfFinish();
}

bool Printing::runDialog(QPrinter& printer, QWindow* parent)
{
    QPrintDialog dialog(&printer);
    dialog.setWindowTitle(QCoreApplication::translate("Printing", "Печать"));
    dialog.setOptions(QAbstractPrintDialog::PrintPageRange | QAbstractPrintDialog::PrintCollateCopies
        | QAbstractPrintDialog::PrintToFile | QAbstractPrintDialog::PrintShowPageSize);
    // Диалог — поверх окна браузера (на Wayland без родителя он открылся бы
    // где угодно и не модально).
    // «Печать в файл»: Qt предлагает только текущую папку, без имени файла,
    // и сам же отказывается её принять. Подставляем «Загрузки/<название>.pdf».
    if (auto* fileName = dialog.findChild<QLineEdit*>(QStringLiteral("filename"))) {
        QString name = printer.docName().trimmed();
        name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]+")), QStringLiteral(" "));
        if (name.isEmpty())
            name = QStringLiteral("page");
        QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
        if (dir.isEmpty())
            dir = QDir::homePath();
        fileName->setText(QDir(dir).filePath(name.left(120) + QStringLiteral(".pdf")));
    }
    dialog.winId();
    if (parent && dialog.windowHandle())
        dialog.windowHandle()->setTransientParent(parent);
    return dialog.exec() == QDialog::Accepted;
}

void Printing::printView(ArmWebView* view, bool domRequest)
{
    WebKitWebView* webView = view ? view->webView() : nullptr;
    if (!webView || !isAvailable()) {
        finishDomRequest(webView, domRequest);
        if (!isAvailable())
            Q_EMIT finished(QCoreApplication::translate("Printing", "Печать недоступна: обновите движок браузера."));
        return;
    }

    auto* job = new PageJob;
    job->webView = webView;
    job->domRequest = domRequest;
    job->printer = std::make_unique<QPrinter>(QPrinter::HighResolution);
    job->printer->setDocName(view->title());
    job->printer->setFullPage(false);
    if (!runDialog(*job->printer, view->window())) {
        finishDomRequest(webView, domRequest);
        delete job;
        return;
    }

    // Бумага и поля — в пунктах, с учётом ориентации.
    const QPageLayout layout = job->printer->pageLayout();
    const QRectF paper = layout.fullRect(QPageLayout::Point);
    QMarginsF margins = layout.margins(QPageLayout::Point);
    if (margins.isNull())
        margins = QMarginsF(36, 36, 36, 36); // 12,7 мм — как в Firefox
    printToPdf()(webView, paper.width(), paper.height(), margins.top(), margins.right(), margins.bottom(), margins.left(), nullptr,
        +[](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<PageJob> job(static_cast<PageJob*>(data));
            GError* error = nullptr;
            GBytes* bytes = printToPdfFinish()(WEBKIT_WEB_VIEW(source), result, &error);
            finishDomRequest(job->webView.get(), job->domRequest);
            if (!bytes) {
                Q_EMIT Printing::instance()->finished(QCoreApplication::translate("Printing", "Не удалось подготовить страницу к печати: %1")
                    .arg(QString::fromUtf8(error ? error->message : "")));
                g_clear_error(&error);
                return;
            }
            gsize size = 0;
            const char* pdf = static_cast<const char*>(g_bytes_get_data(bytes, &size));
            QTemporaryFile file(spoolDir() + QStringLiteral("/page-XXXXXX.pdf"));
            file.setAutoRemove(false);
            if (!file.open() || file.write(pdf, qint64(size)) != qint64(size)) {
                g_bytes_unref(bytes);
                Q_EMIT Printing::instance()->finished(QCoreApplication::translate("Printing", "Не удалось записать файл для печати."));
                return;
            }
            file.close();
            g_bytes_unref(bytes);
            Printing::instance()->send(file.fileName(), *job->printer, true);
        },
        job);
}

void Printing::printPdf(const QString& path, const QString& title, QWindow* parent)
{
    if (!QFile::exists(path))
        return;
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(title);
    if (runDialog(printer, parent))
        send(path, printer, false);
}

void Printing::send(const QString& pdfPath, const QPrinter& printer, bool removeAfter)
{
    // «Печать в файл»: сохраняем готовый PDF.
    if (!printer.outputFileName().isEmpty()) {
        const QString target = printer.outputFileName();
        QFile::remove(target);
        const bool ok = QFile::copy(pdfPath, target);
        if (removeAfter)
            QFile::remove(pdfPath);
        Q_EMIT finished(ok ? QCoreApplication::translate("Printing", "Сохранено в %1").arg(target)
                           : QCoreApplication::translate("Printing", "Не удалось сохранить %1").arg(target));
        return;
    }

    // Параметры диалога — в параметры CUPS, как делает Okular.
    QStringList args;
    if (!printer.printerName().isEmpty())
        args << QStringLiteral("-d") << printer.printerName();
    args << QStringLiteral("-t") << (printer.docName().isEmpty() ? QStringLiteral("ARM Browser") : printer.docName());
    if (printer.copyCount() > 1) {
        args << QStringLiteral("-n") << QString::number(printer.copyCount());
        args << QStringLiteral("-o") << (printer.collateCopies() ? QStringLiteral("collate=true") : QStringLiteral("collate=false"));
    }
    if (printer.printRange() == QPrinter::PageRange && printer.fromPage() > 0)
        args << QStringLiteral("-P") << QStringLiteral("%1-%2").arg(printer.fromPage()).arg(qMax(printer.fromPage(), printer.toPage()));
    switch (printer.duplex()) {
    case QPrinter::DuplexLongSide:
        args << QStringLiteral("-o") << QStringLiteral("sides=two-sided-long-edge");
        break;
    case QPrinter::DuplexShortSide:
        args << QStringLiteral("-o") << QStringLiteral("sides=two-sided-short-edge");
        break;
    case QPrinter::DuplexNone:
        args << QStringLiteral("-o") << QStringLiteral("sides=one-sided");
        break;
    case QPrinter::DuplexAuto:
        break;
    }
    if (printer.colorMode() == QPrinter::GrayScale)
        args << QStringLiteral("-o") << QStringLiteral("print-color-mode=monochrome");
    const QString media = printer.pageLayout().pageSize().key();
    if (!media.isEmpty())
        args << QStringLiteral("-o") << QStringLiteral("media=%1").arg(media);
    args << QStringLiteral("--") << pdfPath;

    const QString printerName = printer.printerName();
    auto* lp = new QProcess(this);
    connect(lp, &QProcess::finished, this, [this, lp, pdfPath, removeAfter, printerName](int code, QProcess::ExitStatus status) {
        const bool ok = status == QProcess::NormalExit && code == 0;
        const QString err = QString::fromLocal8Bit(lp->readAllStandardError()).trimmed();
        if (removeAfter)
            QFile::remove(pdfPath);
        Q_EMIT finished(ok ? QCoreApplication::translate("Printing", "Отправлено на печать: %1").arg(printerName)
                           : QCoreApplication::translate("Printing", "Не удалось напечатать: %1").arg(err));
        lp->deleteLater();
    });
    connect(lp, &QProcess::errorOccurred, this, [this, lp, pdfPath, removeAfter](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        if (removeAfter)
            QFile::remove(pdfPath);
        Q_EMIT finished(QCoreApplication::translate("Printing", "Не найдена команда lp (пакет cups-client)."));
        lp->deleteLater();
    });
    lp->start(QStringLiteral("lp"), args);
}

bool Printing::copyFile(const QString& from, const QUrl& to) const
{
    const QString target = to.isLocalFile() ? to.toLocalFile() : to.toString();
    if (target.isEmpty())
        return false;
    QFile::remove(target);
    return QFile::copy(from, target);
}
