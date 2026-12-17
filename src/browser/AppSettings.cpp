// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppSettings.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QQmlEngine>

AppSettings* AppSettings::instance()
{
    static AppSettings* settings = new AppSettings(QCoreApplication::instance());
    return settings;
}

AppSettings* AppSettings::create(QQmlEngine*, QJSEngine*)
{
    auto* settings = instance();
    QQmlEngine::setObjectOwnership(settings, QQmlEngine::CppOwnership);
    return settings;
}

AppSettings::AppSettings(QObject* parent)
    : QObject(parent)
{
    const KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("Window"));
    m_tabsInTitleBar = group.readEntry("TabsInTitleBar", true);
    m_showBookmarksBar = group.readEntry("ShowBookmarksBar", true);
}

void AppSettings::save()
{
    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("Window"));
    group.writeEntry("TabsInTitleBar", m_tabsInTitleBar);
    group.writeEntry("ShowBookmarksBar", m_showBookmarksBar);
    group.sync();
    Q_EMIT changed();
}

void AppSettings::setTabsInTitleBar(bool value)
{
    if (value == m_tabsInTitleBar)
        return;
    m_tabsInTitleBar = value;
    save();
}

void AppSettings::setShowBookmarksBar(bool value)
{
    if (value == m_showBookmarksBar)
        return;
    m_showBookmarksBar = value;
    save();
}
