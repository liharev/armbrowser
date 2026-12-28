// SPDX-License-Identifier: GPL-3.0-or-later
#include "UrlUtils.h"
#include "LayoutFix.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QClipboard>
#include <QGuiApplication>

#include <QHostAddress>
#include <QRegularExpression>

UrlUtils::UrlUtils(QObject* parent)
    : QObject(parent)
{
    const KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("General"));
    m_searchTemplate = group.readEntry("SearchTemplate", QStringLiteral("https://duckduckgo.com/?q=%s"));
}

void UrlUtils::setSearchTemplate(const QString& tmpl)
{
    if (tmpl == m_searchTemplate || !tmpl.contains(QLatin1String("%s")))
        return;
    m_searchTemplate = tmpl;
    KConfigGroup group(KSharedConfig::openConfig(), QStringLiteral("General"));
    group.writeEntry("SearchTemplate", m_searchTemplate);
    group.sync();
    Q_EMIT searchTemplateChanged();
}

bool UrlUtils::looksLikeAddress(const QString& rawInput)
{
    const QString input = rawInput.trimmed();
    if (input.isEmpty() || input.contains(QLatin1Char(' ')))
        return false;

    static const QRegularExpression scheme(QStringLiteral("^[a-zA-Z][a-zA-Z0-9+.-]*:"));
    if (scheme.match(input).hasMatch()) {
        const QString s = input.section(QLatin1Char(':'), 0, 0).toLower();
        // «site:example.com» — это поисковый запрос, а не схема.
        static const QStringList known { QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("file"),
            QStringLiteral("about"), QStringLiteral("data"), QStringLiteral("view-source"), QStringLiteral("mailto") };
        if (known.contains(s))
            return true;
        // host:port
        static const QRegularExpression hostPort(QStringLiteral("^[^/:]+:\\d+(/.*)?$"));
        return hostPort.match(input).hasMatch();
    }

    QString host = input.section(QLatin1Char('/'), 0, 0).section(QLatin1Char(':'), 0, 0);
    if (host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0)
        return true;
    if (!QHostAddress(host).isNull())
        return true;
    // Доменное имя: есть точка, последняя часть — не цифры и не пустая.
    const int dot = host.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0 || dot == host.size() - 1)
        return false;
    const QString tld = host.mid(dot + 1);
    static const QRegularExpression tldRe(QStringLiteral("^[\\p{L}][\\p{L}\\d-]*$"));
    return tldRe.match(tld).hasMatch();
}

QUrl UrlUtils::fromUserInput(const QString& rawInput) const
{
    const QString input = rawInput.trimmed();
    if (input.isEmpty())
        return {};
    if (looksLikeAddress(input)) {
        QUrl url = QUrl::fromUserInput(input);
        // Без явной схемы предпочитаем https.
        if (!input.contains(QLatin1String("://")) && url.scheme() == QLatin1String("http")
            && url.host() != QLatin1String("localhost") && QHostAddress(url.host()).isNull())
            url.setScheme(QStringLiteral("https"));
        if (url.isValid())
            return url;
    }
    QString query = QString::fromUtf8(QUrl::toPercentEncoding(input));
    return QUrl(QString(m_searchTemplate).replace(QLatin1String("%s"), query));
}

QString UrlUtils::originForLog(const QString& uri)
{
    const QUrl url(uri);
    if (url.scheme() == QLatin1String("blob") || url.scheme() == QLatin1String("data")) {
        const QUrl inner(url.path());
        return url.scheme() + QLatin1Char(' ') + (inner.host().isEmpty() ? QStringLiteral("-") : inner.host());
    }
    return url.scheme() + QLatin1Char(' ') + (url.host().isEmpty() ? QStringLiteral("-") : url.host());
}

QUrl UrlUtils::fromAddressBarInput(const QString& input) const
{
    const QString fixed = LayoutFix::correct(input);
    if (fixed != input)
        qInfo("armbrowser: ввод в адресной строке исправлен по раскладке");
    return fromUserInput(fixed);
}

QString UrlUtils::displayString(const QUrl& url) const
{
    if (url.isEmpty() || url.scheme() == QLatin1String("about"))
        return url.toString();
    QString s = url.toDisplayString(QUrl::RemoveUserInfo);
    if (url.scheme() == QLatin1String("https"))
        s.remove(0, 8);
    if (s.endsWith(QLatin1Char('/')) && url.path() == QLatin1String("/") && url.query().isEmpty())
        s.chop(1);
    return s;
}

void UrlUtils::copyToClipboard(const QString& text) const
{
    QGuiApplication::clipboard()->setText(text);
}
