// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "GRef.h"

#include <QObject>
#include <wpe/webkit.h>

// Общие для всех вкладок объекты движка: дисплей WPE, контекст, сетевая
// сессия (cookies, кэш), настройки и менеджер пользовательского контента
// (сюда подключаются фильтры блокировщика).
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
    WebKitUserContentManager* userContentManager() const { return m_userContent.get(); }
    WebKitSettings* settings() const { return m_settings.get(); }

private:
    WebEngine();
    void applySystemSettings();

    GRef<WPEDisplay> m_display;
    GRef<WebKitWebContext> m_context;
    GRef<WebKitNetworkSession> m_session;
    GRef<WebKitSettings> m_settings;
    GRef<WebKitUserContentManager> m_userContent;
};
