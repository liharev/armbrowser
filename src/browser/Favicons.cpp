// SPDX-License-Identifier: GPL-3.0-or-later
#include "Favicons.h"

#include "webview/NetworkSettings.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QBuffer>
#include <QNetworkProxy>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QQmlEngine>
#include <QStandardPaths>

namespace {

constexpr int kIconSize = 64;
constexpr int kRefreshDays = 14;

// Прокси для значков — тот же, что у страниц, с теми же исключениями.
class ProxyFactory : public QNetworkProxyFactory {
public:
    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override
    {
        auto* settings = NetworkSettings::instance();
        const QUrl proxy(settings->effectiveProxy());
        const QString host = query.peerHostName().toLower();
        for (const QString& direct : settings->directHosts()) {
            if (host == direct || host.endsWith(QLatin1Char('.') + direct))
                return { QNetworkProxy::NoProxy };
        }
        if (proxy.isEmpty() || proxy.host().isEmpty())
            return { QNetworkProxy::NoProxy };
        const auto type = proxy.scheme().startsWith(QLatin1String("socks")) ? QNetworkProxy::Socks5Proxy : QNetworkProxy::HttpProxy;
        return { QNetworkProxy(type, proxy.host(), quint16(proxy.port())) };
    }
};

} // namespace

Favicons* Favicons::instance()
{
    static Favicons* favicons = new Favicons(QCoreApplication::instance());
    return favicons;
}

Favicons* Favicons::create(QQmlEngine*, QJSEngine*)
{
    auto* favicons = instance();
    QQmlEngine::setObjectOwnership(favicons, QQmlEngine::CppOwnership);
    return favicons;
}

Favicons::Favicons(QObject* parent)
    : QObject(parent)
{
    m_dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/favicons");
    QDir().mkpath(m_dir);
    m_network.setProxyFactory(new ProxyFactory);
    m_network.setAutoDeleteReplies(true);
    m_network.setTransferTimeout(15000);
}

QString Favicons::hostKey(const QUrl& url)
{
    QString host = url.host().toLower();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    return host;
}

QString Favicons::pathFor(const QString& host) const
{
    return m_dir + QLatin1Char('/') + host + QStringLiteral(".png");
}

QUrl Favicons::iconFor(const QUrl& page) const
{
    const QString host = hostKey(page);
    if (host.isEmpty())
        return {};
    const QString path = pathFor(host);
    return QFileInfo::exists(path) ? QUrl::fromLocalFile(path) : QUrl();
}

void Favicons::request(const QUrl& page, const QUrl& iconUrl)
{
    const QString scheme = page.scheme();
    if (scheme != QLatin1String("http") && scheme != QLatin1String("https"))
        return;
    const QString host = hostKey(page);
    if (host.isEmpty() || m_pending.contains(host))
        return;
    const QFileInfo cached(pathFor(host));
    if (cached.exists() && cached.lastModified().daysTo(QDateTime::currentDateTime()) < kRefreshDays)
        return;

    QUrl icon = iconUrl;
    const bool fromPage = icon.isValid() && !icon.isEmpty()
        && (icon.scheme() == QLatin1String("http") || icon.scheme() == QLatin1String("https"));
    if (!fromPage) {
        icon = page;
        icon.setPath(QStringLiteral("/favicon.ico"));
        icon.setQuery(QString());
        icon.setFragment(QString());
    }
    download(host, icon, fromPage);
}

void Favicons::download(const QString& host, const QUrl& iconUrl, bool fallbackToIco)
{
    m_pending.insert(host);
    QNetworkRequest request(iconUrl);
    request.setHeader(QNetworkRequest::UserAgentHeader, NetworkSettings::instance()->userAgent());
    QNetworkReply* reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, host, iconUrl, fallbackToIco] {
        m_pending.remove(host);
        QImage image;
        if (reply->error() == QNetworkReply::NoError) {
            const QByteArray data = reply->read(2 << 20); // значок больше 2 МБ — не значок
            QBuffer buffer;
            buffer.setData(data);
            QImageReader reader(&buffer);
            // SVG сразу рисуем в нужном размере, растровые уменьшаем ниже.
            if (reader.format() == "svg" || reader.format() == "svgz")
                reader.setScaledSize(QSize(kIconSize, kIconSize));
            image = reader.read();
            if (image.isNull()) {
                buffer.seek(0);
                image.loadFromData(data);
            }
        }
        if (image.isNull()) {
            // Значок со страницы не открылся — пробуем /favicon.ico сайта.
            if (fallbackToIco) {
                QUrl ico = iconUrl;
                ico.setPath(QStringLiteral("/favicon.ico"));
                ico.setQuery(QString());
                download(host, ico, false);
            }
            return;
        }
        if (image.width() != kIconSize || image.height() != kIconSize)
            image = image.scaled(kIconSize, kIconSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (image.save(pathFor(host), "PNG")) {
            ++m_revision;
            Q_EMIT changed();
        }
    });
}
