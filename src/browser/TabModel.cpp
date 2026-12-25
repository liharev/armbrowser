// SPDX-License-Identifier: GPL-3.0-or-later
#include "TabModel.h"

#include "webview/ArmWebView.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

TabModel::TabModel(QObject* parent)
    : QAbstractListModel(parent)
{
    m_sessionTimer.setSingleShot(true);
    m_sessionTimer.setInterval(2000);
    connect(&m_sessionTimer, &QTimer::timeout, this, &TabModel::saveSession);
    connect(this, &QAbstractItemModel::rowsInserted, this, &TabModel::scheduleSessionSave);
    connect(this, &QAbstractItemModel::rowsRemoved, this, &TabModel::scheduleSessionSave);
    connect(this, &QAbstractItemModel::rowsMoved, this, &TabModel::scheduleSessionSave);
    connect(this, &QAbstractItemModel::dataChanged, this, [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
        if (roles.isEmpty() || roles.contains(UrlRole) || roles.contains(TitleRole))
            scheduleSessionSave();
    });
    connect(this, &TabModel::currentIndexChanged, this, &TabModel::scheduleSessionSave);
    // Последнюю вкладку закрывают вместе с окном: сеанс сохраняем раньше,
    // иначе при следующем запуске не останется ни одной вкладки.
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        if (m_sessionTimer.isActive())
            saveSession();
    });
}

void TabModel::scheduleSessionSave()
{
    if (m_restoring)
        return;
    if (m_tabs.isEmpty()) {
        // Закрыли последнюю вкладку (а с ней и окно): в следующий раз
        // начинаем с чистого листа, а не с закрытых вкладок.
        m_sessionTimer.stop();
        saveSession();
        return;
    }
    m_sessionTimer.start();
}

static QString sessionPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/session.json");
}

void TabModel::saveSession() const
{
    QJsonArray tabs;
    for (const Tab& tab : m_tabs) {
        const QUrl url = tab.url.isEmpty() ? tab.initialUrl : tab.url;
        tabs.append(QJsonObject {
            { QStringLiteral("url"), url.toString() },
            { QStringLiteral("title"), tab.title },
        });
    }
    const QJsonObject root {
        { QStringLiteral("tabs"), tabs },
        { QStringLiteral("current"), m_current },
    };
    QSaveFile file(sessionPath());
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

bool TabModel::restoreSession()
{
    QFile file(sessionPath());
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonArray tabs = root.value(QStringLiteral("tabs")).toArray();
    if (tabs.isEmpty())
        return false;
    const int current = qBound(0, root.value(QStringLiteral("current")).toInt(), int(tabs.size()) - 1);

    // Загружается только активная вкладка, остальные — по мере открытия:
    // десяток сайтов разом на старте занял бы весь бюджет памяти.
    m_restoring = true;
    beginInsertRows(QModelIndex(), int(m_tabs.size()), int(m_tabs.size() + tabs.size()) - 1);
    for (int i = 0; i < tabs.size(); ++i) {
        const QJsonObject o = tabs.at(i).toObject();
        Tab tab;
        tab.uid = m_nextUid++;
        tab.url = QUrl(o.value(QStringLiteral("url")).toString());
        tab.initialUrl = tab.url;
        tab.title = o.value(QStringLiteral("title")).toString();
        tab.unloaded = i != current;
        tab.lastActive = QDateTime::currentDateTimeUtc();
        m_tabs.append(std::move(tab));
    }
    endInsertRows();
    Q_EMIT countChanged();
    m_restoring = false;
    m_current = -1;
    setCurrentIndex(current);
    return true;
}

QUrl TabModel::loadUrl(int uid) const
{
    const int i = indexOfUid(uid);
    if (i < 0)
        return {};
    const Tab& tab = m_tabs.at(i);
    return tab.initialUrl.isEmpty() ? tab.url : tab.initialUrl;
}

void TabModel::setTitle(int uid, const QString& title)
{
    const int i = indexOfUid(uid);
    if (i < 0 || m_tabs.at(i).title == title)
        return;
    m_tabs[i].title = title;
    Q_EMIT dataChanged(index(i), index(i), { TitleRole, Qt::DisplayRole });
}

int TabModel::rowCount(const QModelIndex& parent) const
{
    return parent.isValid() ? 0 : m_tabs.size();
}

QVariant TabModel::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() >= m_tabs.size())
        return {};
    const Tab& tab = m_tabs.at(index.row());
    switch (role) {
    case UidRole:
        return tab.uid;
    case Qt::DisplayRole:
    case TitleRole:
        return tab.title.isEmpty() ? tab.url.toDisplayString() : tab.title;
    case UrlRole:
        return tab.url;
    case InitialUrlRole:
        return tab.initialUrl;
    case AdoptRole:
        return QVariant::fromValue(tab.adopt.data());
    case LoadingRole:
        return tab.loading;
    case PlayingAudioRole:
        return tab.playingAudio;
    case UnloadedRole:
        return tab.unloaded;
    case LastActiveRole:
        return tab.lastActive;
    }
    return {};
}

QHash<int, QByteArray> TabModel::roleNames() const
{
    return {
        { UidRole, "uid" },
        { TitleRole, "title" },
        { UrlRole, "url" },
        { InitialUrlRole, "initialUrl" },
        { AdoptRole, "adopt" },
        { LoadingRole, "loading" },
        { PlayingAudioRole, "playingAudio" },
        { UnloadedRole, "unloaded" },
        { LastActiveRole, "lastActive" },
    };
}

void TabModel::setCurrentIndex(int index)
{
    if (index < 0 || index >= m_tabs.size() || index == m_current)
        return;
    Q_EMIT tabAboutToActivate(m_tabs.at(index).uid);
    if (m_current >= 0 && m_current < m_tabs.size()) {
        m_tabs[m_current].lastActive = QDateTime::currentDateTimeUtc();
        // Пользователь ушёл с вкладки — связь с открывшей больше не действует.
        m_tabs[m_current].openerUid = -1;
    }
    m_current = index;
    Tab& tab = m_tabs[m_current];
    tab.lastActive = QDateTime::currentDateTimeUtc();
    // Выгруженная вкладка загружается снова, когда её открывают.
    if (tab.unloaded)
        setUnloaded(index, false);
    Q_EMIT dataChanged(this->index(index), this->index(index), { LastActiveRole });
    Q_EMIT currentIndexChanged();
    Q_EMIT currentViewChanged();
}

ArmWebView* TabModel::currentView() const
{
    return viewAt(m_current);
}

int TabModel::insertTab(Tab&& tab, bool background, int afterIndex)
{
    int row = afterIndex >= 0 && afterIndex < m_tabs.size() ? afterIndex + 1 : m_tabs.size();
    tab.lastActive = QDateTime::currentDateTimeUtc();
    if (!background && afterIndex >= 0 && m_current >= 0 && m_current < m_tabs.size())
        tab.openerUid = m_tabs.at(m_current).uid;
    beginInsertRows(QModelIndex(), row, row);
    m_tabs.insert(row, std::move(tab));
    endInsertRows();
    if (m_current >= row)
        ++m_current;
    Q_EMIT countChanged();
    if (!background || m_current < 0)
        setCurrentIndex(row);
    else
        Q_EMIT currentIndexChanged();
    return row;
}

int TabModel::openTab(const QUrl& url, bool background, int afterIndex)
{
    Tab tab;
    tab.uid = m_nextUid++;
    tab.url = url;
    tab.initialUrl = url;
    return insertTab(std::move(tab), background, afterIndex);
}

int TabModel::openUnloadedTab(const QUrl& url, int afterIndex)
{
    Tab tab;
    tab.uid = m_nextUid++;
    tab.url = url;
    tab.initialUrl = url;
    tab.unloaded = true;
    return insertTab(std::move(tab), true, afterIndex);
}

int TabModel::openAdoptedTab(WebViewHandle* handle, bool background, int afterIndex)
{
    Tab tab;
    tab.uid = m_nextUid++;
    tab.adopt = handle;
    return insertTab(std::move(tab), background, afterIndex);
}

void TabModel::closeTab(int index)
{
    if (index < 0 || index >= m_tabs.size())
        return;
    const bool wasCurrent = index == m_current;
    const int openerUid = m_tabs.at(index).openerUid;
    Q_EMIT tabAboutToRelease(m_tabs.at(index).uid);
    beginRemoveRows(QModelIndex(), index, index);
    m_tabs.removeAt(index);
    endRemoveRows();
    Q_EMIT countChanged();

    if (m_tabs.isEmpty()) {
        m_current = -1;
        Q_EMIT currentIndexChanged();
        Q_EMIT currentViewChanged();
        Q_EMIT lastTabClosed();
        return;
    }
    if (wasCurrent) {
        // Вкладку только что открыла другая (например, ссылка на файл, и
        // вкладка закрылась сама после начала скачивания) — возвращаемся к
        // открывшей. Иначе, как в большинстве браузеров, — соседняя справа.
        const int opener = openerUid >= 0 ? indexOfUid(openerUid) : -1;
        m_current = -1;
        setCurrentIndex(opener >= 0 ? opener : qMin(index, int(m_tabs.size()) - 1));
    } else if (index < m_current) {
        --m_current;
        Q_EMIT currentIndexChanged();
    }
}

void TabModel::moveTab(int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= m_tabs.size() || to >= m_tabs.size())
        return;
    beginMoveRows(QModelIndex(), from, from, QModelIndex(), to > from ? to + 1 : to);
    m_tabs.move(from, to);
    endMoveRows();
    if (m_current == from)
        m_current = to;
    else if (from < m_current && to >= m_current)
        --m_current;
    else if (from > m_current && to <= m_current)
        ++m_current;
    Q_EMIT currentIndexChanged();
}

int TabModel::indexOfUid(int uid) const
{
    for (int i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs.at(i).uid == uid)
            return i;
    }
    return -1;
}

void TabModel::attachView(int uid, ArmWebView* view)
{
    int i = indexOfUid(uid);
    if (i < 0)
        return;
    m_tabs[i].view = view;
    // Связанное окно отдаётся странице один раз.
    m_tabs[i].adopt = nullptr;
    if (i == m_current)
        Q_EMIT currentViewChanged();
}

void TabModel::detachView(int uid)
{
    int i = indexOfUid(uid);
    if (i < 0)
        return;
    m_tabs[i].view = nullptr;
    if (i == m_current)
        Q_EMIT currentViewChanged();
}

void TabModel::updateState(int uid, const QString& title, const QUrl& url, bool loading, bool playingAudio)
{
    int i = indexOfUid(uid);
    if (i < 0)
        return;
    Tab& tab = m_tabs[i];
    QList<int> roles;
    if (tab.title != title) {
        tab.title = title;
        roles << TitleRole << Qt::DisplayRole;
    }
    if (!url.isEmpty() && tab.url != url) {
        tab.url = url;
        roles << UrlRole;
    }
    if (tab.loading != loading) {
        tab.loading = loading;
        roles << LoadingRole;
    }
    if (tab.playingAudio != playingAudio) {
        tab.playingAudio = playingAudio;
        roles << PlayingAudioRole;
    }
    if (!roles.isEmpty())
        Q_EMIT dataChanged(index(i), index(i), roles);
}

void TabModel::setUnloaded(int index, bool unloaded)
{
    if (index < 0 || index >= m_tabs.size())
        return;
    Tab& tab = m_tabs[index];
    if (tab.unloaded == unloaded)
        return;
    if (unloaded)
        Q_EMIT tabAboutToRelease(tab.uid);
    tab.unloaded = unloaded;
    // Страница загрузится заново по последнему адресу вкладки.
    if (!tab.url.isEmpty())
        tab.initialUrl = tab.url;
    Q_EMIT dataChanged(this->index(index), this->index(index), { UnloadedRole, InitialUrlRole });
}

ArmWebView* TabModel::viewAt(int index) const
{
    if (index < 0 || index >= m_tabs.size())
        return nullptr;
    return m_tabs.at(index).view;
}
