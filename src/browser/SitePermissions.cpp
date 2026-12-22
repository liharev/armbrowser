// SPDX-License-Identifier: GPL-3.0-or-later
#include "SitePermissions.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QMap>
#include <QQmlEngine>
#include <QUrl>

static const QLatin1String kGroup("SitePermissions");
static const QLatin1Char kSeparator('|');

static KConfigGroup permissionsGroup()
{
    return KConfigGroup(KSharedConfig::openStateConfig(), kGroup);
}

SitePermissions* SitePermissions::instance()
{
    static SitePermissions* permissions = new SitePermissions(QCoreApplication::instance());
    return permissions;
}

SitePermissions* SitePermissions::create(QQmlEngine*, QJSEngine*)
{
    auto* permissions = instance();
    QQmlEngine::setObjectOwnership(permissions, QQmlEngine::CppOwnership);
    return permissions;
}

SitePermissions::SitePermissions(QObject* parent)
    : QObject(parent)
{
    // Однократно: eXpress и Max теряют вход, если их вкладка долго простояла
    // замороженной или выгруженной, поэтому их не усыпляем с самого начала.
    // Пользователь может снять отметку, повторно она не появится.
    KConfigGroup meta(KSharedConfig::openStateConfig(), QStringLiteral("SitePermissionsDefaults"));
    if (meta.readEntry("Version", 0) < 1) {
        KConfigGroup group = permissionsGroup();
        for (const char* site : { "https://corp.express", "https://web.max.ru" }) {
            const QString key = QLatin1String(site) + kSeparator + QLatin1String("keepactive");
            if (!group.hasKey(key))
                group.writeEntry(key, true);
        }
        meta.writeEntry("Version", 1);
        meta.sync();
    }
}

QString SitePermissions::siteFor(const QUrl& url)
{
    if (url.host().isEmpty())
        return {};
    QString site = url.scheme() + QLatin1String("://") + url.host().toLower();
    if (url.port() > 0)
        site += QLatin1Char(':') + QString::number(url.port());
    return site;
}

SitePermissions::Decision SitePermissions::decision(const QString& site, const QString& kind) const
{
    if (site.isEmpty())
        return Ask;
    const KConfigGroup group = permissionsGroup();
    const QString key = site + kSeparator + kind;
    if (!group.hasKey(key))
        return Ask;
    return group.readEntry(key, false) ? Allow : Deny;
}

void SitePermissions::remember(const QString& site, const QString& kind, bool allow)
{
    if (site.isEmpty())
        return;
    KConfigGroup group = permissionsGroup();
    group.writeEntry(site + kSeparator + kind, allow);
    group.sync();
    Q_EMIT changed();
}

bool SitePermissions::anyAllowed(const QString& site) const
{
    for (const char* kind : { "camera", "microphone", "display" }) {
        if (decision(site, QLatin1String(kind)) == Allow)
            return true;
    }
    return false;
}

QVariantList SitePermissions::entries() const
{
    QMap<QString, QVariantMap> sites;
    const KConfigGroup group = permissionsGroup();
    const QStringList keys = group.keyList();
    for (const QString& key : keys) {
        const int split = key.lastIndexOf(kSeparator);
        if (split <= 0)
            continue;
        const QString site = key.left(split);
        const QString kind = key.mid(split + 1);
        QVariantMap& entry = sites[site];
        if (entry.isEmpty()) {
            entry.insert(QStringLiteral("site"), site);
            entry.insert(QStringLiteral("camera"), int(Ask));
            entry.insert(QStringLiteral("microphone"), int(Ask));
            entry.insert(QStringLiteral("display"), int(Ask));
            entry.insert(QStringLiteral("autoplay"), -1);
            entry.insert(QStringLiteral("keepActive"), false);
        }
        if (kind == QLatin1String("keepactive"))
            entry.insert(QStringLiteral("keepActive"), group.readEntry(key, false));
        else if (kind == QLatin1String("autoplay"))
            entry.insert(kind, group.readEntry(key, int(AutoplayWithoutSound)));
        else
            entry.insert(kind, group.readEntry(key, false) ? int(Allow) : int(Deny));
    }
    QVariantList result;
    for (const QVariantMap& entry : std::as_const(sites))
        result.append(entry);
    return result;
}

void SitePermissions::forget(const QString& site)
{
    KConfigGroup group = permissionsGroup();
    const QString prefix = site + kSeparator;
    const QStringList keys = group.keyList();
    for (const QString& key : keys) {
        if (key.startsWith(prefix))
            group.deleteEntry(key);
    }
    group.sync();
    Q_EMIT changed();
}

int SitePermissions::autoplay(const QUrl& url) const
{
    const QString site = siteFor(url);
    if (site.isEmpty())
        return AutoplayWithoutSound;
    const int value = permissionsGroup().readEntry(site + kSeparator + QLatin1String("autoplay"), int(AutoplayWithoutSound));
    return qBound(int(AutoplayAllow), value, int(AutoplayDeny));
}

void SitePermissions::setAutoplay(const QUrl& url, int policy)
{
    const QString site = siteFor(url);
    if (site.isEmpty())
        return;
    KConfigGroup group = permissionsGroup();
    const QString key = site + kSeparator + QLatin1String("autoplay");
    // Значение по умолчанию не храним: сайт не загромождает список.
    if (policy == AutoplayWithoutSound)
        group.deleteEntry(key);
    else
        group.writeEntry(key, qBound(int(AutoplayAllow), policy, int(AutoplayDeny)));
    group.sync();
    Q_EMIT changed();
}

bool SitePermissions::keepActive(const QUrl& url) const
{
    const QString site = siteFor(url);
    if (site.isEmpty())
        return false;
    return permissionsGroup().readEntry(site + kSeparator + QLatin1String("keepactive"), false);
}

void SitePermissions::setKeepActive(const QUrl& url, bool keep)
{
    const QString site = siteFor(url);
    if (site.isEmpty())
        return;
    KConfigGroup group = permissionsGroup();
    const QString key = site + kSeparator + QLatin1String("keepactive");
    if (keep)
        group.writeEntry(key, true);
    else
        group.deleteEntry(key);
    group.sync();
    Q_EMIT changed();
}
