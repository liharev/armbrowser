// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// Настройки внешнего вида окна; хранятся в KConfig (группа [Window]).
class AppSettings : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // Вкладки в самом верху окна, без заголовка (как в Firefox).
    Q_PROPERTY(bool tabsInTitleBar READ tabsInTitleBar WRITE setTabsInTitleBar NOTIFY changed)
    Q_PROPERTY(bool showBookmarksBar READ showBookmarksBar WRITE setShowBookmarksBar NOTIFY changed)
    // Браузер по умолчанию в системе: им открываются ссылки из других
    // программ (почта, мессенджеры, документы).
    Q_PROPERTY(bool defaultBrowser READ isDefaultBrowser NOTIFY defaultBrowserChanged)

public:
    static AppSettings* instance();
    static AppSettings* create(QQmlEngine*, QJSEngine*);

    bool tabsInTitleBar() const { return m_tabsInTitleBar; }
    void setTabsInTitleBar(bool);
    bool showBookmarksBar() const { return m_showBookmarksBar; }
    void setShowBookmarksBar(bool);
    bool isDefaultBrowser() const;
    // Записывает браузер в mimeapps.list (ссылки и HTML) и в настройку KDE
    // «Веб-браузер по умолчанию» (kdeglobals, BrowserApplication).
    Q_INVOKABLE void makeDefaultBrowser();
    // Перечитать состояние (его могли сменить в «Параметрах системы»).
    Q_INVOKABLE void refreshDefaultBrowser();

Q_SIGNALS:
    void changed();
    void defaultBrowserChanged();

private:
    explicit AppSettings(QObject* parent = nullptr);
    void save();

    bool m_tabsInTitleBar = true;
    bool m_showBookmarksBar = true;
    bool m_defaultBrowser = false;
};
