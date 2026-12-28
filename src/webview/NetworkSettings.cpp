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
    m_identity = static_cast<Identity>(qBound(0, group.readEntry("Identity", int(WebKitLinux)), int(WebKitLinux)));
    m_customUserAgent = group.readEntry("CustomUserAgent", QString());
    // До 0.8.0 браузер по умолчанию представлялся Safari на macOS. Видеокарта
    // Mali, шрифты Linux и масштаб экрана 1,25 с этой строкой не сходятся, и
    // защита от роботов (Ozon) считала браузер подделкой. Тех, кто не менял
    // строку, переводим на честную «WebKit на Linux» — один раз.
    if (group.readEntry("IdentityVersion", 0) < 2) {
        if (m_identity == Safari)
            m_identity = WebKitLinux;
        KConfigGroup writable(KSharedConfig::openConfig(), QStringLiteral("Network"));
        writable.writeEntry("Identity", int(m_identity));
        writable.writeEntry("IdentityVersion", 2);
        writable.sync();
    }
}

void NetworkSettings::setIdentity(Identity identity)
{
    if (identity == m_identity)
        return;
    m_identity = identity;
    save();
}

void NetworkSettings::setCustomUserAgent(const QString& ua)
{
    if (ua.trimmed() == m_customUserAgent)
        return;
    m_customUserAgent = ua.trimmed();
    save();
}

QString NetworkSettings::userAgent() const
{
    // Версии — как у Firefox и Chromium, установленных на плате (декабрь 2026).
    // Движок — WebKit, поэтому по умолчанию браузер представляется Safari:
    // сайты тогда отдают код, проверенный на WebKit.
    switch (m_identity) {
    case CustomIdentity:
        if (!m_customUserAgent.isEmpty())
            return m_customUserAgent;
        [[fallthrough]];
    case WebKitLinux:
        // Как GNOME Web (тот же движок WPE/WebKitGTK): сайты узнают WebKit
        // («Version/… Safari»), а система — Linux, как и есть на самом деле.
        return QStringLiteral("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.2 Safari/605.1.15");
    case Safari:
        return QStringLiteral("Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.2 Safari/605.1.15");
    case Chrome:
        return QStringLiteral("Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/156.0.0.0 Safari/537.36");
    case Firefox:
        return QStringLiteral("Mozilla/5.0 (X11; Linux x86_64; rv:162.0) Gecko/20100101 Firefox/162.0");
    case Yandex:
        return QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/154.0.0.0 YaBrowser/26.10.0.0 Safari/537.36");
    case Opera:
        return QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/155.0.0.0 Safari/537.36 OPR/170.0.0.0");
    }
    return {};
}

void NetworkSettings::save()
{
    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("Network"));
    group.writeEntry("ProxyMode", int(m_mode));
    group.writeEntry("CustomProxy", m_customProxy);
    group.writeEntry("DirectHosts", m_directHosts);
    group.writeEntry("Identity", int(m_identity));
    group.writeEntry("CustomUserAgent", m_customUserAgent);
    group.sync();
    WebEngine::instance()->applyProxySettings();
    WebEngine::instance()->applyUserAgent();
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
