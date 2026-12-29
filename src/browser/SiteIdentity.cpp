// SPDX-License-Identifier: GPL-3.0-or-later
#include "SiteIdentity.h"
#include "LayoutFix.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QCoreApplication>
#include <QQmlEngine>
#include <QUrl>

#include <algorithm>

namespace {

const char kGroup[] = "SiteIdentity";
const char kRemovedKey[] = "RemovedBuiltins";

QString osToken(SiteIdentity::Device device, SiteIdentity::System system)
{
    const bool mobile = device != SiteIdentity::Desktop;
    if (mobile) {
        if (system == SiteIdentity::IOS)
            return device == SiteIdentity::Phone ? QStringLiteral("iPhone; CPU iPhone OS 18_7 like Mac OS X")
                                                 : QStringLiteral("iPad; CPU OS 18_7 like Mac OS X");
        return QStringLiteral("Linux; Android 14; K"); // телефоны и планшеты — Android
    }
    switch (system) {
    case SiteIdentity::Windows:
        return QStringLiteral("Windows NT 10.0; Win64; x64");
    case SiteIdentity::MacOS:
    case SiteIdentity::IOS:
        return QStringLiteral("Macintosh; Intel Mac OS X 10_15_7");
    case SiteIdentity::Linux:
    case SiteIdentity::Android:
        break;
    }
    return QStringLiteral("X11; Linux x86_64");
}

} // namespace

SiteIdentity* SiteIdentity::instance()
{
    static SiteIdentity* s = new SiteIdentity(QCoreApplication::instance());
    return s;
}

SiteIdentity* SiteIdentity::create(QQmlEngine*, QJSEngine*)
{
    auto* s = instance();
    QQmlEngine::setObjectOwnership(s, QQmlEngine::CppOwnership);
    return s;
}

QList<SiteIdentity::Rule> SiteIdentity::builtinRules()
{
    // Яндекс Документы печатают через скрытый фрейм только для Chrome (для
    // Safari — скачивают PDF без печати).
    // Telegram для «OS X» рисует эмодзи системным шрифтом Apple, которого в
    // Linux нет.
    return {
        { QStringLiteral("docs.yandex.ru"), Chrome, Desktop, Linux, true },
        { QStringLiteral("volga.yandex.ru"), Chrome, Desktop, Linux, true },
        // Google — как Firefox: «Печать» скачивает PDF с командой печати при
        // открытии, и браузер открывает его с диалогом печати. Для Chrome
        // Google ждёт его встроенный просмотрщик PDF и через несколько минут
        // печатает экран страницы.
        { QStringLiteral("docs.google.com"), Firefox, Desktop, Linux, true },
        { QStringLiteral("web.telegram.org"), WebKit, Desktop, Linux, true },
        // Ozon — как Safari на macOS. Его антибот (проверка abt-challenge)
        // отклоняет «Safari на Linux»: так представляется движок WebKit без
        // окна, которым пользуются боты. Safari на macOS согласуется со всем,
        // что проверка видит у нашего движка (WebKit, «Apple GPU»); на
        // проверочных запусках Ozon пропускал так, а с WebKit на Linux —
        // блокировал (инцидент fab_chlg).
        { QStringLiteral("ozon.ru"), Safari, Desktop, MacOS, true },
    };
}

SiteIdentity::SiteIdentity(QObject* parent)
    : QObject(parent)
{
    const KConfigGroup group(KSharedConfig::openConfig(), QString::fromLatin1(kGroup));
    m_removed = group.readEntry(kRemovedKey, QStringList());
    const QStringList keys = group.keyList();
    for (const QString& host : keys) {
        if (host == QLatin1String(kRemovedKey))
            continue;
        const QStringList v = group.readEntry(host, QString()).split(QLatin1Char(','));
        if (v.size() != 3)
            continue;
        Rule r;
        r.host = host;
        r.browser = static_cast<Browser>(qBound(0, v.at(0).toInt(), int(Yandex)));
        r.device = static_cast<Device>(qBound(0, v.at(1).toInt(), int(Phone)));
        r.system = static_cast<System>(qBound(0, v.at(2).toInt(), int(IOS)));
        m_custom.append(r);
    }
}

void SiteIdentity::save() const
{
    KConfigGroup group(KSharedConfig::openConfig(), QString::fromLatin1(kGroup));
    group.deleteGroup();
    KConfigGroup fresh(KSharedConfig::openConfig(), QString::fromLatin1(kGroup));
    for (const Rule& r : m_custom)
        fresh.writeEntry(r.host, QStringLiteral("%1,%2,%3").arg(int(r.browser)).arg(int(r.device)).arg(int(r.system)));
    if (!m_removed.isEmpty())
        fresh.writeEntry(kRemovedKey, m_removed);
    fresh.sync();
}

QString SiteIdentity::userAgentForHost(const QString& rawHost) const
{
    const QString host = rawHost.toLower();
    if (host.isEmpty())
        return {};
    const QList<Rule> rules = effectiveRules();
    for (QString h = host; !h.isEmpty();) {
        for (const Rule& r : rules) {
            if (r.host == h)
                return identityFor(r.browser, r.device, r.system).userAgent;
        }
        const int dot = h.indexOf(QLatin1Char('.'));
        if (dot < 0)
            break;
        h = h.mid(dot + 1);
    }
    return {};
}

QList<SiteIdentity::Rule> SiteIdentity::effectiveRules() const
{
    QList<Rule> result;
    for (const Rule& b : builtinRules()) {
        if (m_removed.contains(b.host))
            continue;
        bool overridden = false;
        for (const Rule& c : m_custom)
            overridden = overridden || c.host == b.host;
        if (!overridden)
            result.append(b);
    }
    for (Rule c : m_custom) {
        for (const Rule& b : builtinRules())
            c.builtin = c.builtin || b.host == c.host;
        result.append(c);
    }
    std::sort(result.begin(), result.end(), [](const Rule& a, const Rule& b) { return a.host < b.host; });
    return result;
}

bool SiteIdentity::builtinsChanged() const
{
    if (!m_removed.isEmpty())
        return true;
    for (const Rule& b : builtinRules()) {
        for (const Rule& c : m_custom) {
            if (c.host == b.host && (c.browser != b.browser || c.device != b.device || c.system != b.system))
                return true;
        }
    }
    return false;
}

QVariantList SiteIdentity::rules() const
{
    QVariantList list;
    for (const Rule& r : effectiveRules()) {
        list.append(QVariantMap {
            { QStringLiteral("host"), r.host },
            { QStringLiteral("browser"), int(r.browser) },
            { QStringLiteral("device"), int(r.device) },
            { QStringLiteral("system"), int(r.system) },
            { QStringLiteral("builtin"), r.builtin },
            { QStringLiteral("summary"), summaryFor(r.browser, r.device, r.system) },
            { QStringLiteral("userAgent"), identityFor(r.browser, r.device, r.system).userAgent },
        });
    }
    return list;
}

SiteIdentity::Identity SiteIdentity::identityFor(Browser browser, Device device, System system)
{
    const bool mobile = device != Desktop;
    const bool ios = mobile ? system == IOS : false;
    const bool android = mobile && !ios;
    const QString os = osToken(device, system);
    Identity id;
    id.maxTouchPoints = mobile ? 5 : 0;
    if (ios)
        id.platform = device == Phone ? QStringLiteral("iPhone") : QStringLiteral("iPad");
    else if (android)
        id.platform = QStringLiteral("Linux armv8l");
    else if (system == Windows)
        id.platform = QStringLiteral("Win32");
    else if (system == MacOS || system == IOS)
        id.platform = QStringLiteral("MacIntel");
    else
        id.platform = QStringLiteral("Linux x86_64");

    switch (browser) {
    case Firefox: {
        id.vendor = QString();
        if (ios) {
            id.userAgent = QStringLiteral("Mozilla/5.0 (%1) AppleWebKit/605.1.15 (KHTML, like Gecko) FxiOS/162.0 Mobile/15E148 Safari/605.1.15").arg(os);
        } else if (android) {
            id.userAgent = QStringLiteral("Mozilla/5.0 (Android 14; %1; rv:162.0) Gecko/162.0 Firefox/162.0")
                               .arg(device == Phone ? QStringLiteral("Mobile") : QStringLiteral("Tablet"));
        } else {
            QString ffOs = os;
            if (system == MacOS || system == IOS)
                ffOs = QStringLiteral("Macintosh; Intel Mac OS X 10.15");
            id.userAgent = QStringLiteral("Mozilla/5.0 (%1; rv:162.0) Gecko/20100101 Firefox/162.0").arg(ffOs);
        }
        break;
    }
    case Chrome:
    case Yandex: {
        id.vendor = QStringLiteral("Google Inc.");
        const QString ya = browser == Yandex ? QStringLiteral(" YaBrowser/26.10.0.0") : QString();
        if (ios) {
            id.vendor = QStringLiteral("Apple Computer, Inc.");
            id.userAgent = browser == Yandex
                ? QStringLiteral("Mozilla/5.0 (%1) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.0 YaBrowser/26.10.0.0 Mobile/15E148 Safari/604.1").arg(os)
                : QStringLiteral("Mozilla/5.0 (%1) AppleWebKit/605.1.15 (KHTML, like Gecko) CriOS/156.0.0.0 Mobile/15E148 Safari/604.1").arg(os);
        } else {
            const QString chromeVersion = browser == Yandex ? QStringLiteral("154.0.0.0") : QStringLiteral("156.0.0.0");
            const QString mob = device == Phone ? (browser == Yandex ? QStringLiteral(" Mobile") : QStringLiteral(" Mobile")) : QString();
            id.userAgent = QStringLiteral("Mozilla/5.0 (%1) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/%2%3%4 Safari/537.36")
                               .arg(os, chromeVersion, ya, mob);
        }
        break;
    }
    case WebKit:
    case Safari:
        id.vendor = QStringLiteral("Apple Computer, Inc.");
        if (ios) {
            id.userAgent = QStringLiteral("Mozilla/5.0 (%1) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.2 Mobile/15E148 Safari/604.1").arg(os);
        } else {
            // «Как есть» — честная строка для этой системы; Safari на
            // компьютере — всегда macOS.
            const QString desktopOs = browser == Safari && !android ? osToken(Desktop, MacOS) : os;
            id.userAgent = QStringLiteral("Mozilla/5.0 (%1) AppleWebKit/605.1.15 (KHTML, like Gecko) Version/26.2%2 Safari/605.1.15")
                               .arg(desktopOs, android && device == Phone ? QStringLiteral(" Mobile") : QString());
            if (browser == Safari && !android)
                id.platform = QStringLiteral("MacIntel");
        }
        break;
    }
    return id;
}

QString SiteIdentity::userAgentFor(int browser, int device, int system) const
{
    return identityFor(static_cast<Browser>(browser), static_cast<Device>(device), static_cast<System>(system)).userAgent;
}

QString SiteIdentity::summaryFor(int browser, int device, int system) const
{
    static const char* const browsers[] = { "WebKit (как есть)", "Safari", "Google Chrome", "Mozilla Firefox", "Яндекс Браузер" };
    static const char* const devices[] = { "компьютер", "планшет", "телефон" };
    static const char* const systems[] = { "Linux", "Windows", "macOS", "Android", "iOS" };
    return QStringLiteral("%1 · %2 · %3")
        .arg(QString::fromUtf8(browsers[qBound(0, browser, 4)]), QString::fromUtf8(devices[qBound(0, device, 2)]),
            QString::fromUtf8(systems[qBound(0, system, 4)]));
}

QString SiteIdentity::normalizeHost(const QString& input) const
{
    QString text = input.trimmed();
    if (text.isEmpty())
        return {};
    // «щящтюкг» — это «ozon.ru», набранный в русской раскладке.
    if (!text.contains(QLatin1Char('.'))) {
        const QString converted = LayoutFix::convert(text);
        if (converted.contains(QLatin1Char('.')))
            text = converted;
    }
    if (!text.contains(QLatin1String("://")))
        text.prepend(QStringLiteral("https://"));
    QString host = QUrl(text).host().toLower();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    if (!host.contains(QLatin1Char('.')) && host != QLatin1String("localhost"))
        return {};
    return host;
}

void SiteIdentity::setRule(const QString& rawHost, int browser, int device, int system)
{
    const QString host = normalizeHost(rawHost);
    if (host.isEmpty())
        return;
    m_removed.removeAll(host);
    for (int i = 0; i < m_custom.size(); ++i) {
        if (m_custom.at(i).host == host)
            m_custom.removeAt(i--);
    }
    Rule r;
    r.host = host;
    r.browser = static_cast<Browser>(qBound(0, browser, int(Yandex)));
    r.device = static_cast<Device>(qBound(0, device, int(Phone)));
    r.system = static_cast<System>(qBound(0, system, int(IOS)));
    // Правило совпало со встроенным — хранить его не нужно.
    bool sameAsBuiltin = false;
    for (const Rule& b : builtinRules())
        sameAsBuiltin = sameAsBuiltin || (b.host == host && b.browser == r.browser && b.device == r.device && b.system == r.system);
    if (!sameAsBuiltin)
        m_custom.append(r);
    save();
    Q_EMIT changed();
}

void SiteIdentity::removeRule(const QString& host)
{
    for (int i = 0; i < m_custom.size(); ++i) {
        if (m_custom.at(i).host == host)
            m_custom.removeAt(i--);
    }
    for (const Rule& b : builtinRules()) {
        if (b.host == host && !m_removed.contains(host))
            m_removed.append(host);
    }
    save();
    Q_EMIT changed();
}

void SiteIdentity::restoreBuiltins()
{
    m_removed.clear();
    for (const Rule& b : builtinRules()) {
        for (int i = 0; i < m_custom.size(); ++i) {
            if (m_custom.at(i).host == b.host)
                m_custom.removeAt(i--);
        }
    }
    save();
    Q_EMIT changed();
}
