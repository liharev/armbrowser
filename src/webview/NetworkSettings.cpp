// SPDX-License-Identifier: GPL-3.0-or-later
#include "NetworkSettings.h"

#include "WebEngine.h"

#include <KConfig>
#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QQmlEngine>
#include <QUrl>

NetworkSettings* NetworkSettings::instance()
{
    static NetworkSettings* settings = new NetworkSettings(QCoreApplication::instance());
    return settings;
}

NetworkSettings* NetworkSettings::create(QQmlEngine*, QJSEngine*)
{
    auto* settings = instance();
    QQmlEngine::setObjectOwnership(settings, QQmlEngine::CppOwnership);
    return settings;
}

NetworkSettings::NetworkSettings(QObject* parent)
    : QObject(parent)
{
    const KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("Network"));
    m_mode = static_cast<Mode>(qBound(0, group.readEntry("ProxyMode", int(SystemKde)), int(Custom)));
    m_customProxy = group.readEntry("CustomProxy", QString());
    m_directHosts = group.readEntry("DirectHosts", QStringList());
}

void NetworkSettings::save()
{
    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("Network"));
    group.writeEntry("ProxyMode", int(m_mode));
    group.writeEntry("CustomProxy", m_customProxy);
    group.writeEntry("DirectHosts", m_directHosts);
    group.sync();
    WebEngine::instance()->applyProxySettings();
    Q_EMIT changed();
}

void NetworkSettings::setMode(Mode mode)
{
    if (mode == m_mode)
        return;
    m_mode = mode;
    save();
}

void NetworkSettings::setCustomProxy(const QString& proxy)
{
    if (proxy.trimmed() == m_customProxy)
        return;
    m_customProxy = proxy.trimmed();
    save();
}

void NetworkSettings::setDirectHosts(const QStringList& hosts)
{
    QStringList clean;
    for (QString host : hosts) {
        host = host.trimmed().toLower();
        // Разрешаем вставить адрес целиком: https://www.ozon.ru/... -> ozon.ru
        if (host.contains(QLatin1String("://")))
            host = QUrl(host).host();
        if (host.startsWith(QLatin1String("www.")))
            host.remove(0, 4);
        if (host.startsWith(QLatin1String("*.")))
            host.remove(0, 2);
        if (!host.isEmpty() && !clean.contains(host))
            clean.append(host);
    }
    if (clean == m_directHosts)
        return;
    m_directHosts = clean;
    save();
}

void NetworkSettings::addDirectHost(const QString& host)
{
    setDirectHosts(m_directHosts + QStringList { host });
}

QString NetworkSettings::kdeProxy() const
{
    KConfig kio(QStringLiteral("kioslaverc"), KConfig::NoGlobals);
    const KConfigGroup group(&kio, QStringLiteral("Proxy Settings"));
    if (group.readEntry("ProxyType", 0) != 1) // 1 — прокси, заданный вручную
        return {};
    // Формат KDE: "socks://127.0.0.1 10808" или "http://127.0.0.1:10809".
    auto parse = [](QString value, const QString& scheme) -> QString {
        value = value.trimmed();
        if (value.isEmpty())
            return {};
        value.replace(QLatin1Char(' '), QLatin1Char(':'));
        QUrl url(value.contains(QLatin1String("://")) ? value : scheme + QLatin1String("://") + value);
        if (url.host().isEmpty() || url.port() <= 0)
            return {};
        return QStringLiteral("%1://%2:%3").arg(scheme, url.host()).arg(url.port());
    };
    // SOCKS предпочтительнее: так настроен Firefox, и через этот вход xray
    // правильно разводит российские и зарубежные сайты.
    const QString socks = parse(group.readEntry("socksProxy", QString()), QStringLiteral("socks5"));
    if (!socks.isEmpty())
        return socks;
    return parse(group.readEntry("httpsProxy", group.readEntry("httpProxy", QString())), QStringLiteral("http"));
}

QStringList NetworkSettings::kdeNoProxy() const
{
    KConfig kio(QStringLiteral("kioslaverc"), KConfig::NoGlobals);
    const KConfigGroup group(&kio, QStringLiteral("Proxy Settings"));
    return group.readEntry("NoProxyFor", QString()).split(QLatin1Char(','), Qt::SkipEmptyParts);
}

QString NetworkSettings::effectiveProxy() const
{
    switch (m_mode) {
    case SystemKde:
        return kdeProxy();
    case Custom:
        return m_customProxy;
    case NoProxy:
        break;
    }
    return {};
}

QStringList NetworkSettings::ignoreHosts() const
{
    QStringList hosts { QStringLiteral("localhost"), QStringLiteral("127.0.0.0/8"), QStringLiteral("::1") };
    if (m_mode == SystemKde) {
        for (const QString& h : kdeNoProxy())
            hosts.append(h.trimmed());
    }
    for (const QString& h : m_directHosts) {
        hosts.append(h);
        hosts.append(QStringLiteral("*.") + h);
    }
    hosts.removeDuplicates();
    return hosts;
}
