// SPDX-License-Identifier: GPL-3.0-or-later
#include "TabModel.h"

#include "webview/ArmWebView.h"

TabModel::TabModel(QObject* parent)
    : QAbstractListModel(parent)
{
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
    if (m_current >= 0 && m_current < m_tabs.size())
        m_tabs[m_current].lastActive = QDateTime::currentDateTimeUtc();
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
        // Как в большинстве браузеров: переходим на соседнюю справа вкладку.
        m_current = -1;
        setCurrentIndex(qMin(index, int(m_tabs.size()) - 1));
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
    if (!unloaded)
        tab.initialUrl = tab.url; // страница загрузится заново по последнему адресу
    Q_EMIT dataChanged(this->index(index), this->index(index), { UnloadedRole, InitialUrlRole });
}

ArmWebView* TabModel::viewAt(int index) const
{
    if (index < 0 || index >= m_tabs.size())
        return nullptr;
    return m_tabs.at(index).view;
}
