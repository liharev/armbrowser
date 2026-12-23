// SPDX-License-Identifier: GPL-3.0-or-later
#include "History.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlEngine>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTimeZone>

#include <algorithm>

namespace {
constexpr int kHistoryLimit = 5000;
}

// --- UrlListModel -----------------------------------------------------------

UrlListModel::UrlListModel(const QString& fileName, QObject* parent)
    : QAbstractListModel(parent)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    m_path = dir + QLatin1Char('/') + fileName;
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(5000);
    connect(&m_saveTimer, &QTimer::timeout, this, &UrlListModel::save);
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        if (m_saveTimer.isActive())
            save();
    });
    connect(this, &QAbstractItemModel::rowsInserted, this, &UrlListModel::countChanged);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &UrlListModel::countChanged);
    connect(this, &QAbstractItemModel::modelReset, this, &UrlListModel::countChanged);
}

int UrlListModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : int(m_entries.size());
}

QVariant UrlListModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_entries.size())
        return {};
    const Entry& e = m_entries.at(index.row());
    switch (role) {
    case UrlRole:
        return e.url;
    case Qt::DisplayRole:
    case TitleRole:
        return e.title.isEmpty() ? e.url.toDisplayString() : e.title;
    case LastVisitRole:
        return e.lastVisit;
    case VisitCountRole:
        return e.visitCount;
    case IconRole:
        return e.icon;
    case CustomTitleRole:
        return e.title;
    }
    return {};
}

QHash<int, QByteArray> UrlListModel::roleNames() const
{
    return {
        { UrlRole, "url" },
        { TitleRole, "title" },
        { LastVisitRole, "lastVisit" },
        { VisitCountRole, "visitCount" },
        { IconRole, "customIcon" },
        { CustomTitleRole, "customTitle" },
    };
}

int UrlListModel::indexOf(const QUrl& url) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).url == url)
            return i;
    }
    return -1;
}

QList<UrlListModel::Entry> UrlListModel::match(const QString& text, int limit) const
{
    const QString needle = text.trimmed();
    if (needle.isEmpty())
        return {};
    struct Scored {
        double score;
        const Entry* entry;
    };
    QList<Scored> found;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (const Entry& e : m_entries) {
        const QString host = e.url.host();
        const QString url = e.url.toString(QUrl::RemoveScheme | QUrl::StripTrailingSlash).mid(2); // без "//"
        double score = 0;
        if (host.startsWith(needle, Qt::CaseInsensitive) || host.startsWith(QLatin1String("www.") + needle, Qt::CaseInsensitive))
            score = 3; // начало имени сайта — то, что обычно и вводят
        else if (url.contains(needle, Qt::CaseInsensitive))
            score = 2;
        else if (e.title.contains(needle, Qt::CaseInsensitive))
            score = 1;
        else
            continue;
        // Чаще и недавно посещённые — выше.
        const double days = e.lastVisit.isValid() ? e.lastVisit.secsTo(now) / 86400.0 : 365;
        score += std::min(2.0, e.visitCount / 10.0) + 1.0 / (1.0 + days);
        found.append({ score, &e });
    }
    std::sort(found.begin(), found.end(), [](const Scored& a, const Scored& b) { return a.score > b.score; });
    QList<Entry> result;
    for (int i = 0; i < found.size() && i < limit; ++i)
        result.append(*found.at(i).entry);
    return result;
}

QVariantList UrlListModel::search(const QString& text, int limit) const
{
    QVariantList result;
    for (const Entry& e : match(text, limit))
        result.append(QVariantMap { { QStringLiteral("url"), e.url }, { QStringLiteral("title"), e.title } });
    return result;
}

void UrlListModel::remove(int index)
{
    if (index < 0 || index >= m_entries.size())
        return;
    beginRemoveRows(QModelIndex(), index, index);
    m_entries.removeAt(index);
    endRemoveRows();
    scheduleSave();
}

void UrlListModel::clear()
{
    beginResetModel();
    m_entries.clear();
    endResetModel();
    scheduleSave();
}

void UrlListModel::scheduleSave()
{
    m_saveTimer.start();
}

void UrlListModel::load()
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonArray array = QJsonDocument::fromJson(file.readAll()).array();
    beginResetModel();
    m_entries.clear();
    m_entries.reserve(array.size());
    for (const QJsonValue& v : array) {
        const QJsonObject o = v.toObject();
        Entry e;
        e.url = QUrl(o.value(QStringLiteral("url")).toString());
        e.title = o.value(QStringLiteral("title")).toString();
        e.lastVisit = QDateTime::fromSecsSinceEpoch(qint64(o.value(QStringLiteral("time")).toDouble()), QTimeZone::UTC);
        e.visitCount = o.value(QStringLiteral("visits")).toInt();
        e.icon = o.value(QStringLiteral("icon")).toString();
        if (e.url.isValid())
            m_entries.append(e);
    }
    endResetModel();
}

void UrlListModel::save()
{
    QJsonArray array;
    for (const Entry& e : std::as_const(m_entries)) {
        QJsonObject o {
            { QStringLiteral("url"), e.url.toString() },
            { QStringLiteral("title"), e.title },
            { QStringLiteral("time"), double(e.lastVisit.toSecsSinceEpoch()) },
            { QStringLiteral("visits"), e.visitCount },
        };
        if (!e.icon.isEmpty())
            o.insert(QStringLiteral("icon"), e.icon);
        array.append(o);
    }
    QSaveFile file(m_path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(array).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

// --- History ----------------------------------------------------------------

History* History::instance()
{
    static History* history = new History(QCoreApplication::instance());
    return history;
}

History* History::create(QQmlEngine*, QJSEngine*)
{
    auto* history = instance();
    QQmlEngine::setObjectOwnership(history, QQmlEngine::CppOwnership);
    return history;
}

History::History(QObject* parent)
    : UrlListModel(QStringLiteral("history.json"), parent)
{
    load();
}

void History::addVisit(const QUrl& url, const QString& title)
{
    const QString scheme = url.scheme();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return;
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const int i = indexOf(url);
    if (i >= 0) {
        Entry& e = m_entries[i];
        // Повторный вызов из-за смены заголовка — не новое посещение.
        const bool sameVisit = e.lastVisit.secsTo(now) < 30;
        if (!title.isEmpty())
            e.title = title;
        if (!sameVisit)
            ++e.visitCount;
        e.lastVisit = now;
        // Свежие записи держим в начале списка.
        if (i > 0) {
            beginMoveRows(QModelIndex(), i, i, QModelIndex(), 0);
            m_entries.move(i, 0);
            endMoveRows();
        }
        Q_EMIT dataChanged(index(0), index(0));
    } else {
        beginInsertRows(QModelIndex(), 0, 0);
        m_entries.prepend({ url, title, now, 1 });
        endInsertRows();
        if (m_entries.size() > kHistoryLimit) {
            beginRemoveRows(QModelIndex(), kHistoryLimit, int(m_entries.size()) - 1);
            m_entries.resize(kHistoryLimit);
            endRemoveRows();
        }
    }
    scheduleSave();
}

QVariantList History::suggestions(const QString& text, int limit) const
{
    QVariantList result;
    QSet<QUrl> seen;
    auto append = [&](const QList<Entry>& entries, bool bookmark) {
        for (const Entry& e : entries) {
            if (result.size() >= limit || seen.contains(e.url))
                continue;
            seen.insert(e.url);
            result.append(QVariantMap {
                { QStringLiteral("url"), e.url },
                { QStringLiteral("title"), e.title },
                { QStringLiteral("bookmark"), bookmark },
            });
        }
    };
    append(Bookmarks::instance()->match(text, 3), true);
    append(match(text, limit), false);
    return result;
}

// --- Bookmarks --------------------------------------------------------------

Bookmarks* Bookmarks::instance()
{
    static Bookmarks* bookmarks = new Bookmarks(QCoreApplication::instance());
    return bookmarks;
}

Bookmarks* Bookmarks::create(QQmlEngine*, QJSEngine*)
{
    auto* bookmarks = instance();
    QQmlEngine::setObjectOwnership(bookmarks, QQmlEngine::CppOwnership);
    return bookmarks;
}

Bookmarks::Bookmarks(QObject* parent)
    : UrlListModel(QStringLiteral("bookmarks.json"), parent)
{
    // revision объявлен с NOTIFY countChanged: увеличиваем до уведомления.
    auto bump = [this] { ++m_revision; };
    connect(this, &QAbstractItemModel::rowsAboutToBeInserted, this, bump);
    connect(this, &QAbstractItemModel::rowsAboutToBeRemoved, this, bump);
    connect(this, &QAbstractItemModel::modelAboutToBeReset, this, bump);
    load();
}

bool Bookmarks::isBookmarked(const QUrl& url) const
{
    return indexOf(url) >= 0;
}

void Bookmarks::toggle(const QUrl& url, const QString& title)
{
    if (url.isEmpty())
        return;
    const int i = indexOf(url);
    if (i >= 0) {
        remove(i);
        return;
    }
    // Новые закладки — в конец, как добавляли.
    const int row = int(m_entries.size());
    beginInsertRows(QModelIndex(), row, row);
    m_entries.append({ url, title, QDateTime::currentDateTimeUtc(), 0, {} });
    endInsertRows();
    scheduleSave();
}

void Bookmarks::update(int index, const QString& title, const QUrl& url, const QString& icon)
{
    if (index < 0 || index >= m_entries.size() || !url.isValid() || url.isEmpty())
        return;
    Entry& e = m_entries[index];
    e.title = title.trimmed();
    e.url = url;
    e.icon = icon;
    ++m_revision;
    const QModelIndex i = this->index(index);
    Q_EMIT dataChanged(i, i);
    Q_EMIT countChanged(); // revision: пересчёт isBookmarked() и панели
    scheduleSave();
}
