// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "GRef.h"

#include <QObject>
#include <wpe/webkit.h>

// Общие для всех вкладок объекты движка: дисплей WPE, контекст, сетевая
// сессия (cookies, кэш) и настройки. Менеджер пользовательского контента у
// каждой вкладки свой (см. AdBlocker).
class WebEngine : public QObject {
    Q_OBJECT
public:
    static WebEngine* instance();

    // Дисплей подключается лениво: EGL-дисплей Qt появляется только после
    // инициализации графики первого окна.
    WPEDisplay* display();

    WebKitWebView* createWebView();
    WebKitWebView* createRelatedWebView(WebKitWebView* related);

    WebKitNetworkSession* networkSession() const { return m_session.get(); }
    WebKitWebContext* webContext() const { return m_context.get(); }
    WebKitSettings* settings() const { return m_settings.get(); }

    // Прокси сетевой сессии по NetworkSettings.
    void applyProxySettings();
    // Идентификация браузера (User-Agent) по NetworkSettings.
    void applyUserAgent();
    // Завершить сетевой процесс движка: WebKit сразу запускает новый, и все
    // соединения с сайтами открываются заново. Лечит «мёртвые» соединения
    // (HTTP/2 через прокси или LTE), на которых висят все запросы к сайту.
    void resetNetworkProcess();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    WebEngine();
    void applySystemSettings();
    // «Представление для сайтов» (SiteIdentity): скрипты для страниц и
    // строки User-Agent для расширения веб-процесса.
    void installIdentityScripts(WebKitUserContentManager* manager);
    void rebuildIdentityRules();

    QList<WebKitUserContentManager*> m_contentManagers; // живые, без ссылки
    QList<WebKitUserScript*> m_identityScripts;

    GRef<WPEDisplay> m_display;
    GRef<WebKitWebContext> m_context;
    GRef<WebKitNetworkSession> m_session;
    GRef<WebKitSettings> m_settings;
};
