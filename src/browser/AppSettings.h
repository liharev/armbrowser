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

public:
    static AppSettings* instance();
    static AppSettings* create(QQmlEngine*, QJSEngine*);

    bool tabsInTitleBar() const { return m_tabsInTitleBar; }
    void setTabsInTitleBar(bool);
    bool showBookmarksBar() const { return m_showBookmarksBar; }
    void setShowBookmarksBar(bool);

Q_SIGNALS:
    void changed();

private:
    explicit AppSettings(QObject* parent = nullptr);
    void save();

    bool m_tabsInTitleBar = true;
    bool m_showBookmarksBar = true;
};
