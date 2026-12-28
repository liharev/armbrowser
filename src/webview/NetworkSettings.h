// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// Прокси браузера.
//
// По умолчанию — SOCKS-прокси из системных настроек KDE (как настроен
// Firefox на этой плате: xray, 127.0.0.1:10808). Сайты из списка
// исключений идут напрямую, мимо прокси: так магазины и банки, которые
// не пускают через VPN, видят обычный домашний адрес.
class NetworkSettings : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(Mode mode READ mode WRITE setMode NOTIFY changed)
    Q_PROPERTY(QString customProxy READ customProxy WRITE setCustomProxy NOTIFY changed)
    Q_PROPERTY(QStringList directHosts READ directHosts WRITE setDirectHosts NOTIFY changed)
    // Прокси, который сейчас действует (для показа в настройках).
    Q_PROPERTY(QString effectiveProxy READ effectiveProxy NOTIFY changed)
    // Каким браузером представляться сайтам.
    Q_PROPERTY(Identity identity READ identity WRITE setIdentity NOTIFY changed)
    Q_PROPERTY(QString customUserAgent READ customUserAgent WRITE setCustomUserAgent NOTIFY changed)
    Q_PROPERTY(QString userAgent READ userAgent NOTIFY changed)

public:
    enum Mode { SystemKde, NoProxy, Custom };
    Q_ENUM(Mode)
    // Порядок совпадает со списком в настройках.
    // Значения хранятся в настройках числом: новые — только в конец.
    // WebKitLinux — честная строка (движок WebKit, Linux), как у GNOME Web.
    enum Identity { Safari, Chrome, Firefox, Yandex, Opera, CustomIdentity, WebKitLinux };
    Q_ENUM(Identity)

    Identity identity() const { return m_identity; }
    void setIdentity(Identity);
    QString customUserAgent() const { return m_customUserAgent; }
    void setCustomUserAgent(const QString&);
    // Строка User-Agent для страниц и загрузок.
    QString userAgent() const;

    static NetworkSettings* instance();
    static NetworkSettings* create(QQmlEngine*, QJSEngine*);

    Mode mode() const { return m_mode; }
    void setMode(Mode);
    QString customProxy() const { return m_customProxy; }
    void setCustomProxy(const QString&);
    QStringList directHosts() const { return m_directHosts; }
    void setDirectHosts(const QStringList&);

    // URI прокси ("socks5://127.0.0.1:10808") или пусто — без прокси.
    QString effectiveProxy() const;
    // Адреса без прокси в формате GLib ("ozon.ru", "*.ozon.ru", "127.0.0.1").
    QStringList ignoreHosts() const;

    // Добавить сайт в исключения (из меню страницы).
    Q_INVOKABLE void addDirectHost(const QString& host);

Q_SIGNALS:
    void changed();

private:
    explicit NetworkSettings(QObject* parent = nullptr);
    void save();

    // Прокси KDE: kioslaverc, группа [Proxy Settings].
    QString kdeProxy() const;
    QStringList kdeNoProxy() const;

    Mode m_mode = SystemKde;
    Identity m_identity = Safari;
    QString m_customUserAgent;
    QString m_customProxy;
    QStringList m_directHosts;
};
