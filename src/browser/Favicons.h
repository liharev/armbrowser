// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

class QJSEngine;
class QQmlEngine;

// Значки сайтов для вкладок и панели закладок.
//
// В WPE (в отличие от WebKitGTK) нет API базы значков, поэтому адрес значка
// берётся со страницы после загрузки, а сам значок скачивается через тот же
// прокси, что и страницы, и хранится на диске в PNG 64×64 — по одному на
// сайт. В памяти значки не держатся: QML загружает их из файлов.
class Favicons : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    // Увеличивается, когда появился новый значок: для привязок iconFor().
    Q_PROPERTY(int revision READ revision NOTIFY changed)

public:
    static Favicons* instance();
    static Favicons* create(QQmlEngine*, QJSEngine*);

    int revision() const { return m_revision; }

    // file:// адрес значка сайта или пустой адрес, если значка ещё нет.
    Q_INVOKABLE QUrl iconFor(const QUrl& page) const;
    // Страница загрузилась; iconUrl — адрес значка из её <link rel=icon>
    // (пустой — попробовать /favicon.ico).
    Q_INVOKABLE void request(const QUrl& page, const QUrl& iconUrl);

Q_SIGNALS:
    void changed();

private:
    explicit Favicons(QObject* parent = nullptr);
    QString pathFor(const QString& host) const;
    static QString hostKey(const QUrl& url);
    void download(const QString& host, const QUrl& iconUrl, bool fallbackToIco);

    QString m_dir;
    QNetworkAccessManager m_network;
    QSet<QString> m_pending;
    int m_revision = 0;
};
