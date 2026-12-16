// SPDX-License-Identifier: GPL-3.0-or-later
#include "WebEngine.h"

#include "ArmDisplayQt.h"
#include "adblock/AdBlocker.h"
#include "browser/DownloadModel.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QGuiApplication>
#include <QStandardPaths>
#include <QStyleHints>

WebEngine* WebEngine::instance()
{
    static WebEngine* engine = new WebEngine;
    return engine;
}

// Каталог расширения веб-процесса: переменная окружения (для отладки),
// каталог рядом с исполняемым файлом (запуск из дерева сборки) или
// каталог установки.
static QString extensionsDirectory()
{
    const QString fromEnv = qEnvironmentVariable("ARMBROWSER_EXTENSIONS_DIR");
    if (!fromEnv.isEmpty())
        return fromEnv;
    const QString local = QCoreApplication::applicationDirPath() + QStringLiteral("/extensions");
    if (QFileInfo::exists(local + QStringLiteral("/libarmbrowser-extension.so")))
        return local;
    return QStringLiteral(ARMBROWSER_EXTENSIONS_DIR);
}

WebEngine::WebEngine()
{
    const QString dataDir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/web");
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/web");
    QDir().mkpath(dataDir);
    QDir().mkpath(cacheDir);

    m_session = GRef<WebKitNetworkSession>::adopt(webkit_network_session_new(dataDir.toUtf8().constData(), cacheDir.toUtf8().constData()));
    // Не принимать сторонние cookies: меньше слежки и меньше данных в памяти.
    webkit_cookie_manager_set_accept_policy(webkit_network_session_get_cookie_manager(m_session.get()),
        WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY);
    webkit_network_session_set_itp_enabled(m_session.get(), TRUE);
    // Все загрузки (по ссылке, из контекстного меню, Content-Disposition)
    // проходят через сессию.
    g_signal_connect(m_session.get(), "download-started", G_CALLBACK(+[](WebKitNetworkSession*, WebKitDownload* download, gpointer) {
        DownloadModel::instance()->add(download);
    }), nullptr);

    m_context = GRef<WebKitWebContext>::adopt(webkit_web_context_new());
    webkit_web_context_set_cache_model(m_context.get(), WEBKIT_CACHE_MODEL_WEB_BROWSER);
    webkit_web_context_set_web_process_extensions_directory(m_context.get(), extensionsDirectory().toUtf8().constData());
    webkit_web_context_set_spell_checking_enabled(m_context.get(), TRUE);
    const char* const languages[] = { "ru_RU", "en_US", nullptr };
    webkit_web_context_set_spell_checking_languages(m_context.get(), languages);
    const char* const preferred[] = { "ru-RU", "ru", "en-US", "en", nullptr };
    webkit_web_context_set_preferred_languages(m_context.get(), preferred);

    m_settings = GRef<WebKitSettings>::adopt(webkit_settings_new());
    webkit_settings_set_enable_developer_extras(m_settings.get(), TRUE);
    webkit_settings_set_enable_webgl(m_settings.get(), TRUE);
    webkit_settings_set_enable_media(m_settings.get(), TRUE);
    webkit_settings_set_enable_mediasource(m_settings.get(), TRUE);
    webkit_settings_set_enable_page_cache(m_settings.get(), TRUE);
    webkit_settings_set_javascript_can_open_windows_automatically(m_settings.get(), FALSE);
}

WPEDisplay* WebEngine::display()
{
    if (m_display)
        return m_display.get();

    auto display = GRef<WPEDisplay>::adopt(arm_display_qt_new());
    GErrorPtr error;
    if (!wpe_display_connect(display.get(), error.out())) {
        qWarning("Не удалось подключить дисплей WPE: %s", error.message());
        return nullptr;
    }
    m_display = std::move(display);

    applySystemSettings();
    // Тема, шрифт и другие параметры KDE применяются к страницам сразу
    // при их изменении в системе.
    auto* hints = QGuiApplication::styleHints();
    connect(hints, &QStyleHints::colorSchemeChanged, this, &WebEngine::applySystemSettings);
    connect(hints, &QStyleHints::cursorFlashTimeChanged, this, &WebEngine::applySystemSettings);
    connect(hints, &QStyleHints::mouseDoubleClickIntervalChanged, this, &WebEngine::applySystemSettings);
    // Смена шрифта приложения приходит событием (сигнал fontChanged устарел).
    qGuiApp->installEventFilter(this);
    return m_display.get();
}

bool WebEngine::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == qGuiApp && event->type() == QEvent::ApplicationFontChange)
        applySystemSettings();
    return QObject::eventFilter(watched, event);
}

void WebEngine::applySystemSettings()
{
    if (!m_display)
        return;
    WPESettings* settings = wpe_display_get_settings(m_display.get());
    auto* hints = QGuiApplication::styleHints();

    auto set = [settings](const char* key, GVariant* value) {
        GErrorPtr error;
        if (!wpe_settings_set_value(settings, key, value, WPE_SETTINGS_SOURCE_APPLICATION, error.out()))
            qWarning("WPE setting %s: %s", key, error.message());
    };

    // Тёмная тема KDE -> prefers-color-scheme: dark на сайтах.
    set(WPE_SETTING_DARK_MODE, g_variant_new_boolean(hints->colorScheme() == Qt::ColorScheme::Dark));

    const QFont font = QGuiApplication::font();
    const QString fontName = QStringLiteral("%1 %2").arg(font.family()).arg(font.pointSizeF() > 0 ? font.pointSizeF() : 10.0);
    set(WPE_SETTING_FONT_NAME, g_variant_new_string(fontName.toUtf8().constData()));

    if (hints->cursorFlashTime() > 0)
        set(WPE_SETTING_CURSOR_BLINK_TIME, g_variant_new_uint32(static_cast<guint32>(hints->cursorFlashTime())));
    set(WPE_SETTING_DOUBLE_CLICK_TIME, g_variant_new_uint32(static_cast<guint32>(hints->mouseDoubleClickInterval())));
    set(WPE_SETTING_DRAG_THRESHOLD, g_variant_new_uint32(static_cast<guint32>(hints->startDragDistance())));
}

WebKitWebView* WebEngine::createWebView()
{
    WPEDisplay* wpeDisplay = display();
    if (!wpeDisplay)
        return nullptr;
    // Свой менеджер содержимого у каждой вкладки: фильтр блокировщика
    // рекламы можно снять с одного сайта, не трогая остальные. Сам
    // скомпилированный фильтр общий и памяти на вкладку почти не занимает.
    auto userContent = GRef<WebKitUserContentManager>::adopt(webkit_user_content_manager_new());
    AdBlocker::instance()->registerContentManager(userContent.get());
    return WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
        "display", wpeDisplay,
        "web-context", m_context.get(),
        "network-session", m_session.get(),
        "settings", m_settings.get(),
        "user-content-manager", userContent.get(),
        nullptr));
}

WebKitWebView* WebEngine::createRelatedWebView(WebKitWebView* related)
{
    WPEDisplay* wpeDisplay = display();
    if (!wpeDisplay)
        return nullptr;
    // Связанное окно (window.open) наследует контекст, сессию и настройки
    // родителя и может общаться с ним через window.opener.
    return WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW,
        "display", wpeDisplay,
        "related-view", related,
        nullptr));
}
