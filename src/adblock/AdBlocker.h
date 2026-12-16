// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "webview/GRef.h"

#include <QDateTime>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QtQml/qqmlregistration.h>

#include <wpe/webkit.h>

template<>
struct GRefTraits<WebKitUserContentFilter> {
    static WebKitUserContentFilter* ref(WebKitUserContentFilter* p) { return webkit_user_content_filter_ref(p); }
    static void unref(WebKitUserContentFilter* p) { webkit_user_content_filter_unref(p); }
};

class QJSEngine;
class QNetworkReply;
class QQmlEngine;

// Блокировщик рекламы на правилах блокировки контента WebKit.
//
// Списки (по умолчанию RU AdList + EasyList) скачиваются раз в несколько
// дней, преобразуются в правила WebKit в отдельном потоке и компилируются
// движком в байткод на диске. Скомпилированный фильтр общий для всех
// страниц: на каждую вкладку он почти не тратит памяти.
//
// У каждой страницы свой WebKitUserContentManager, поэтому на сайтах из
// списка исключений фильтр снимается только с их вкладок.
class AdBlocker : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(AdBlock)
    QML_SINGLETON

    Q_PROPERTY(bool enabled READ isEnabled WRITE setEnabled NOTIFY enabledChanged)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString errorString READ errorString NOTIFY statusChanged)
    Q_PROPERTY(int ruleCount READ ruleCount NOTIFY statusChanged)
    Q_PROPERTY(QDateTime lastUpdate READ lastUpdate NOTIFY statusChanged)
    Q_PROPERTY(QStringList sources READ sources WRITE setSources NOTIFY sourcesChanged)
    Q_PROPERTY(QStringList allowedSites READ allowedSites NOTIFY allowedSitesChanged)

public:
    enum Status { Idle, Downloading, Compiling, Ready, Error };
    Q_ENUM(Status)

    static AdBlocker* instance();
    static AdBlocker* create(QQmlEngine*, QJSEngine*);

    // Загружает скомпилированный фильтр и при необходимости обновляет списки.
    void start();

    bool isEnabled() const { return m_enabled; }
    void setEnabled(bool);
    Status status() const { return m_status; }
    QString errorString() const { return m_error; }
    int ruleCount() const { return m_ruleCount; }
    QDateTime lastUpdate() const { return m_lastUpdate; }
    QStringList sources() const { return m_sources; }
    void setSources(const QStringList&);
    QStringList allowedSites() const { return m_allowedSites; }

    Q_INVOKABLE void updateNow();
    Q_INVOKABLE bool isSiteAllowed(const QUrl& url) const;
    // allowed = true — на сайте реклама не блокируется.
    Q_INVOKABLE void setSiteAllowed(const QUrl& url, bool allowed);

    // Менеджер содержимого новой страницы; хранится слабая ссылка.
    void registerContentManager(WebKitUserContentManager*);
    // Вызывается при начале загрузки страницы в основном фрейме.
    void applyForUrl(WebKitUserContentManager*, const QUrl& url);

Q_SIGNALS:
    void enabledChanged();
    void statusChanged();
    void sourcesChanged();
    void allowedSitesChanged();

private:
    explicit AdBlocker(QObject* parent = nullptr);

    struct Manager {
        WebKitUserContentManager* manager = nullptr; // слабая ссылка
        QUrl url;
        bool filterApplied = false;
    };

    void setStatus(Status, const QString& error = QString());
    void loadStoredFilter();
    void downloadNext();
    void onDownloadFinished(QNetworkReply*);
    void compile();
    void onCompiled(WebKitUserContentFilter*, const QString& error);
    void applyAll();
    void apply(Manager&);
    void saveSettings();
    QString listPath(int index) const;
    static QString siteKey(const QUrl& url);
    static void onManagerDestroyed(gpointer data, GObject* where);

    QString m_dataDir;
    GRef<WebKitUserContentFilterStore> m_store;
    GRef<WebKitUserContentFilter> m_filter;
    QList<Manager> m_managers;

    QNetworkAccessManager m_network;
    int m_downloadIndex = -1;
    bool m_anyListChanged = false;
    QTimer m_updateTimer;

    bool m_enabled = true;
    Status m_status = Idle;
    QString m_error;
    int m_ruleCount = 0;
    QDateTime m_lastUpdate;
    QStringList m_sources;
    QStringList m_allowedSites;
};
