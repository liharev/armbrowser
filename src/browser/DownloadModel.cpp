// SPDX-License-Identifier: GPL-3.0-or-later
#include "DownloadModel.h"
#include "UrlUtils.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QQmlEngine>
#include <QStandardPaths>

#include <algorithm>
#include <zlib.h>

DownloadModel* DownloadModel::instance()
{
    static DownloadModel* model = new DownloadModel(QCoreApplication::instance());
    return model;
}

DownloadModel* DownloadModel::create(QQmlEngine*, QJSEngine*)
{
    auto* model = instance();
    QQmlEngine::setObjectOwnership(model, QQmlEngine::CppOwnership);
    return model;
}

DownloadModel::DownloadModel(QObject* parent)
    : QAbstractListModel(parent)
{
    connect(this, &QAbstractItemModel::rowsInserted, this, &DownloadModel::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &DownloadModel::countChanged);
    load();
}

static QString downloadsPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/downloads.json");
}

void DownloadModel::load()
{
    QFile file(downloadsPath());
    if (!file.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue& v : QJsonDocument::fromJson(file.readAll()).array()) {
        const QJsonObject o = v.toObject();
        Item item;
        item.path = o.value(QStringLiteral("path")).toString();
        // Файл удалили или перенесли — в списке он не нужен.
        if (item.path.isEmpty() || !QFileInfo::exists(item.path))
            continue;
        item.fileName = QFileInfo(item.path).fileName();
        item.source = QUrl(o.value(QStringLiteral("source")).toString());
        item.state = Finished;
        item.progress = 1;
        item.received = quint64(QFileInfo(item.path).size());
        item.total = item.received;
        m_items.append(std::move(item));
    }
}

void DownloadModel::save() const
{
    QJsonArray array;
    for (const Item& item : m_items) {
        if (item.state != Finished || array.size() >= 50)
            continue;
        array.append(QJsonObject {
            { QStringLiteral("path"), item.path },
            { QStringLiteral("source"), item.source.toString() },
        });
    }
    QSaveFile file(downloadsPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(array).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

int DownloadModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(m_items.size());
}

QVariant DownloadModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_items.size())
        return {};
    const Item& item = m_items.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
    case FileNameRole:
        return item.fileName;
    case PathRole:
        return item.path;
    case SourceRole:
        return item.source;
    case StateRole:
        return item.state;
    case ProgressRole:
        return item.progress;
    case ReceivedRole:
        return qreal(item.received);
    case TotalRole:
        return qreal(item.total);
    case ErrorRole:
        return item.error;
    }
    return {};
}

QHash<int, QByteArray> DownloadModel::roleNames() const
{
    return {
        { FileNameRole, "fileName" },
        { PathRole, "path" },
        { SourceRole, "source" },
        { StateRole, "downloadState" },
        { ProgressRole, "progress" },
        { ReceivedRole, "received" },
        { TotalRole, "total" },
        { ErrorRole, "error" },
    };
}

int DownloadModel::activeCount() const
{
    return int(std::count_if(m_items.cbegin(), m_items.cend(), [](const Item& i) { return i.state == InProgress; }));
}

double DownloadModel::progress() const
{
    double sum = 0;
    int n = 0;
    for (const Item& i : m_items) {
        if (i.state == InProgress) {
            sum += i.progress;
            ++n;
        }
    }
    return n ? sum / n : 0;
}

void DownloadModel::add(WebKitDownload* download)
{
    Item item;
    item.download = download;
    if (WebKitURIRequest* request = webkit_download_get_request(download))
        item.source = QUrl(QString::fromUtf8(webkit_uri_request_get_uri(request)));
    item.fileName = QFileInfo(item.source.path()).fileName();

    webkit_download_set_allow_overwrite(download, FALSE);
    g_signal_connect(download, "decide-destination", G_CALLBACK(onDecideDestination), this);
    g_signal_connect(download, "notify::estimated-progress", G_CALLBACK(onProgress), this);
    g_signal_connect(download, "finished", G_CALLBACK(onFinished), this);
    g_signal_connect(download, "failed", G_CALLBACK(onFailed), this);

    // Новые загрузки — сверху списка.
    beginInsertRows(QModelIndex(), 0, 0);
    m_items.prepend(std::move(item));
    endInsertRows();
    Q_EMIT activeChanged();
}

// PDF просит напечатать себя при открытии: /OpenAction с печатью (скрипт
// print() или именованное действие Print). Так делают Google Документы и
// Таблицы для Firefox и Safari: «Печать» скачивает такой PDF, а Firefox
// открывает его в своём просмотрщике (pdf.js), и тот сразу показывает диалог
// печати. Скрипт может лежать в сжатом потоке — небольшие потоки
// распаковываем.
static bool pdfRequestsPrint(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > (256 << 20))
        return false;
    const QByteArray head = file.read(5);
    if (head != "%PDF-")
        return false;
    file.seek(0);
    const QByteArray data = file.readAll();
    if (!data.contains("/OpenAction") && !data.contains("/JavaScript"))
        return false;
    auto mentionsPrint = [](const QByteArray& text) {
        // В строках PDF скобки экранируются: «this.print\(…\)».
        return text.contains("print(") || text.contains("print (") || text.contains("print\\(")
            || text.contains("/N /Print") || text.contains("/N/Print");
    };
    if (mentionsPrint(data))
        return true;
    // Сжатые потоки (FlateDecode) до 256 КБ.
    qsizetype pos = 0;
    while ((pos = data.indexOf("stream", pos)) >= 0) {
        qsizetype start = pos + 6;
        if (start < data.size() && data.at(start) == '\r')
            ++start;
        if (start < data.size() && data.at(start) == '\n')
            ++start;
        const qsizetype end = data.indexOf("endstream", start);
        if (end < 0)
            break;
        pos = end + 9;
        if (end - start <= 0 || end - start > (256 << 10) || data.mid(qMax<qsizetype>(0, start - 300), 300).indexOf("FlateDecode") < 0)
            continue;
        z_stream zs {};
        if (inflateInit(&zs) != Z_OK)
            continue;
        QByteArray out(1 << 20, Qt::Uninitialized);
        zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.constData() + start));
        zs.avail_in = uInt(end - start);
        zs.next_out = reinterpret_cast<Bytef*>(out.data());
        zs.avail_out = uInt(out.size());
        inflate(&zs, Z_SYNC_FLUSH);
        out.truncate(out.size() - qsizetype(zs.avail_out));
        inflateEnd(&zs);
        if (mentionsPrint(out))
            return true;
    }
    return false;
}

static void logDownload(WebKitDownload* download, const char* suggested, const char* where)
{
    WebKitURIRequest* request = webkit_download_get_request(download);
    WebKitURIResponse* response = webkit_download_get_response(download);
    const char* mime = response ? webkit_uri_response_get_mime_type(response) : nullptr;
    const QString ext = QFileInfo(QString::fromUtf8(suggested ? suggested : "")).suffix().toLower();
    qInfo("armbrowser: загрузка: %s, тип %s, расширение %s — %s",
        qPrintable(UrlUtils::originForLog(request ? QString::fromUtf8(webkit_uri_request_get_uri(request)) : QString())),
        mime ? mime : "-", ext.isEmpty() ? "-" : qPrintable(ext), where);
}

void DownloadModel::addForViewing(WebKitDownload* download, bool printNow)
{
    g_object_ref(download);
    g_object_set_data(G_OBJECT(download), "armbrowser-print-now", GINT_TO_POINTER(printNow ? 1 : 0));
    g_signal_connect(download, "decide-destination", G_CALLBACK(+[](WebKitDownload* d, const char* suggested, gpointer) -> gboolean {
        logDownload(d, suggested, "в окно просмотра PDF");
        QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/pdf");
        QDir().mkpath(dir);
        QString name = suggested ? QString::fromUtf8(suggested) : QString();
        if (!name.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
            name += QStringLiteral(".pdf");
        const QString path = uniquePath(dir, name);
        g_object_set_data_full(G_OBJECT(d), "armbrowser-path", g_strdup(path.toUtf8().constData()), g_free);
        webkit_download_set_destination(d, path.toUtf8().constData());
        return TRUE;
    }), nullptr);
    g_signal_connect(download, "failed", G_CALLBACK(+[](WebKitDownload* d, GError*, gpointer) {
        g_object_set_data(G_OBJECT(d), "armbrowser-failed", GINT_TO_POINTER(1));
    }), nullptr);
    g_signal_connect(download, "finished", G_CALLBACK(+[](WebKitDownload* d, DownloadModel* self) {
        const auto* path = static_cast<const char*>(g_object_get_data(G_OBJECT(d), "armbrowser-path"));
        if (path && !g_object_get_data(G_OBJECT(d), "armbrowser-failed")) {
            const QString file = QString::fromUtf8(path);
            Q_EMIT self->pdfReady(file, QFileInfo(file).completeBaseName(),
                GPOINTER_TO_INT(g_object_get_data(G_OBJECT(d), "armbrowser-print-now")) != 0 || pdfRequestsPrint(file));
        }
        g_object_unref(d);
    }), this);
}

int DownloadModel::indexOf(WebKitDownload* download) const
{
    for (int i = 0; i < m_items.size(); ++i) {
        if (m_items.at(i).download.get() == download)
            return i;
    }
    return -1;
}

void DownloadModel::changed(int row)
{
    Q_EMIT dataChanged(index(row), index(row));
    Q_EMIT activeChanged();
}

QString DownloadModel::uniquePath(const QString& dir, const QString& fileName)
{
    QString name = QFileInfo(fileName).fileName(); // без каталогов из имени сервера
    if (name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
        name = QStringLiteral("download");
    QString path = QDir(dir).filePath(name);
    if (!QFileInfo::exists(path))
        return path;
    const QFileInfo info(name);
    // "report.pdf" -> "report (1).pdf", "archive.tar.gz" -> "archive (1).tar.gz"
    QString base = info.completeBaseName();
    QString suffix = info.suffix().isEmpty() ? QString() : QLatin1Char('.') + info.suffix();
    if (base.endsWith(QLatin1String(".tar"), Qt::CaseInsensitive)) {
        suffix.prepend(base.right(4));
        base.chop(4);
    }
    for (int n = 1; n < 10000; ++n) {
        path = QDir(dir).filePath(QStringLiteral("%1 (%2)%3").arg(base).arg(n).arg(suffix));
        if (!QFileInfo::exists(path))
            return path;
    }
    return path;
}

gboolean DownloadModel::onDecideDestination(WebKitDownload* download, const char* suggested, DownloadModel* self)
{
    logDownload(download, suggested, "в «Загрузки»");
    const int row = self->indexOf(download);
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    QDir().mkpath(dir);
    const QString path = uniquePath(dir, suggested ? QString::fromUtf8(suggested) : QString());
    webkit_download_set_destination(download, path.toUtf8().constData());
    if (row >= 0) {
        Item& item = self->m_items[row];
        item.path = path;
        item.fileName = QFileInfo(path).fileName();
        self->changed(row);
        Q_EMIT self->started(item.fileName);
    }
    return TRUE;
}

void DownloadModel::onProgress(WebKitDownload* download, GParamSpec*, DownloadModel* self)
{
    const int row = self->indexOf(download);
    if (row < 0)
        return;
    Item& item = self->m_items[row];
    item.progress = webkit_download_get_estimated_progress(download);
    item.received = webkit_download_get_received_data_length(download);
    if (WebKitURIResponse* response = webkit_download_get_response(download))
        item.total = webkit_uri_response_get_content_length(response);
    self->changed(row);
}

void DownloadModel::onFinished(WebKitDownload* download, DownloadModel* self)
{
    const int row = self->indexOf(download);
    if (row < 0)
        return;
    Item& item = self->m_items[row];
    // WebKit присылает finished и после failed.
    if (item.state == InProgress) {
        item.state = Finished;
        item.progress = 1;
        self->save();
        // Как Firefox: PDF, который просит печать при открытии, сразу
        // открывается в окне просмотра с диалогом печати (файл остаётся в
        // «Загрузках»).
        if (!item.path.isEmpty() && pdfRequestsPrint(item.path)) {
            qInfo("armbrowser: скачанный PDF просит печать при открытии — окно просмотра с печатью");
            Q_EMIT self->pdfReady(item.path, QFileInfo(item.path).completeBaseName(), true);
        }
    }
    self->changed(row);
}

void DownloadModel::onFailed(WebKitDownload* download, GError* error, DownloadModel* self)
{
    const int row = self->indexOf(download);
    if (row < 0)
        return;
    Item& item = self->m_items[row];
    if (g_error_matches(error, WEBKIT_DOWNLOAD_ERROR, WEBKIT_DOWNLOAD_ERROR_CANCELLED_BY_USER)) {
        item.state = Cancelled;
    } else {
        item.state = Failed;
        item.error = QString::fromUtf8(error->message);
    }
    self->changed(row);
}

void DownloadModel::cancel(int index)
{
    if (index >= 0 && index < m_items.size() && m_items.at(index).state == InProgress)
        webkit_download_cancel(m_items.at(index).download.get());
}

void DownloadModel::open(int index)
{
    if (index >= 0 && index < m_items.size() && m_items.at(index).state == Finished)
        QDesktopServices::openUrl(QUrl::fromLocalFile(m_items.at(index).path));
}

void DownloadModel::openFolder(int index)
{
    if (index >= 0 && index < m_items.size())
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_items.at(index).path).absolutePath()));
}

void DownloadModel::remove(int index)
{
    if (index < 0 || index >= m_items.size())
        return;
    cancel(index);
    if (m_items.at(index).download)
        g_signal_handlers_disconnect_by_data(m_items.at(index).download.get(), this);
    beginRemoveRows(QModelIndex(), index, index);
    m_items.removeAt(index);
    endRemoveRows();
    Q_EMIT activeChanged();
    save();
}

void DownloadModel::clearInactive()
{
    for (int i = int(m_items.size()) - 1; i >= 0; --i) {
        if (m_items.at(i).state != InProgress)
            remove(i);
    }
}

void DownloadModel::openDownloadsFolder()
{
    QString dir = QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (dir.isEmpty())
        dir = QDir::homePath();
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}
