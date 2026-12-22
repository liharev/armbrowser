// SPDX-License-Identifier: GPL-3.0-or-later
#include "AppSettings.h"

#include <KConfig>
#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QQmlEngine>
#include <QStandardPaths>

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
    refreshDefaultBrowser();
}

static const QLatin1String kDesktopFile("org.armbrowser.ArmBrowser.desktop");
static const char* const kBrowserMimeTypes[] = {
    "x-scheme-handler/http",
    "x-scheme-handler/https",
    "text/html",
    "application/xhtml+xml",
};

void AppSettings::refreshDefaultBrowser()
{
    // По mimeapps.list пользователя: им пользуются и KDE, и xdg-open.
    KConfig mimeApps(QStringLiteral("mimeapps.list"), KConfig::NoGlobals, QStandardPaths::GenericConfigLocation);
    const KConfigGroup defaults(&mimeApps, QStringLiteral("Default Applications"));
    const QStringList https = defaults.readXdgListEntry("x-scheme-handler/https");
    const bool isDefault = !https.isEmpty() && https.first() == kDesktopFile;
    if (isDefault != m_defaultBrowser) {
        m_defaultBrowser = isDefault;
        Q_EMIT defaultBrowserChanged();
    }
}

bool AppSettings::isDefaultBrowser() const
{
    return m_defaultBrowser;
}

void AppSettings::makeDefaultBrowser()
{
    KConfig mimeApps(QStringLiteral("mimeapps.list"), KConfig::NoGlobals, QStandardPaths::GenericConfigLocation);
    KConfigGroup defaults(&mimeApps, QStringLiteral("Default Applications"));
    KConfigGroup added(&mimeApps, QStringLiteral("Added Associations"));
    for (const char* mime : kBrowserMimeTypes) {
        defaults.writeXdgListEntry(mime, QStringList { kDesktopFile });
        // В списке связей — первым, остальные браузеры остаются выбором.
        QStringList list = added.readXdgListEntry(mime);
        list.removeAll(kDesktopFile);
        list.prepend(kDesktopFile);
        added.writeXdgListEntry(mime, list);
    }
    mimeApps.sync();

    // Настройка KDE «Веб-браузер» в «Приложениях по умолчанию».
    KConfig globals(QStringLiteral("kdeglobals"), KConfig::NoGlobals);
    KConfigGroup general(&globals, QStringLiteral("General"));
    general.writeEntry("BrowserApplication", QString(kDesktopFile));
    globals.sync();

    refreshDefaultBrowser();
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
