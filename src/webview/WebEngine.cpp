// SPDX-License-Identifier: GPL-3.0-or-later
#include "WebEngine.h"
#include <csignal>
#include <QSet>
#include <QFile>

#include "ArmDisplayQt.h"
#include "ArmWebView.h"
#include "adblock/AdBlocker.h"
#include "browser/DownloadModel.h"
#include <QJsonDocument>
#include <QJsonArray>
#include "browser/SiteIdentity.h"
#include "NetworkSettings.h"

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

    // Сетевой процесс: кэши держит в памяти умеренно, остальное — на SSD.
    {
        WebKitMemoryPressureSettings* network = webkit_memory_pressure_settings_new();
        // Через сетевой процесс идёт и потоковое видео: при низком пределе
        // он постоянно чистил кэши посреди воспроизведения.
        webkit_memory_pressure_settings_set_memory_limit(network, 768);
        webkit_network_session_set_memory_pressure_settings(network);
        webkit_memory_pressure_settings_free(network);
    }

    m_session = GRef<WebKitNetworkSession>::adopt(webkit_network_session_new(dataDir.toUtf8().constData(), cacheDir.toUtf8().constData()));
    WebKitCookieManager* cookies = webkit_network_session_get_cookie_manager(m_session.get());
    // Без постоянного хранилища cookies живут только до закрытия браузера:
    // входы на сайты не запоминаются.
    webkit_cookie_manager_set_persistent_storage(cookies, QString(dataDir + QStringLiteral("/cookies.sqlite")).toUtf8().constData(),
        WEBKIT_COOKIE_PERSISTENT_STORAGE_SQLITE);
    // Не принимать сторонние cookies: меньше слежки и меньше данных в памяти.
    // Для опытов (ARMBROWSER_DEBUG_COOKIES): all — принимать все cookies,
    // noitp — без защиты от слежки, all-noitp — и то и другое.
    const QByteArray cookieDebug = qgetenv("ARMBROWSER_DEBUG_COOKIES");
    webkit_cookie_manager_set_accept_policy(cookies, cookieDebug.startsWith("all") ? WEBKIT_COOKIE_POLICY_ACCEPT_ALWAYS : WEBKIT_COOKIE_POLICY_ACCEPT_NO_THIRD_PARTY);
    applyProxySettings();
    webkit_network_session_set_itp_enabled(m_session.get(), !cookieDebug.contains("noitp"));
    if (!cookieDebug.isEmpty())
        qInfo("armbrowser: опыт с cookies: %s", cookieDebug.constData());
    // Все загрузки (по ссылке, из контекстного меню, Content-Disposition)
    // проходят через сессию.
    g_signal_connect(m_session.get(), "download-started", G_CALLBACK(+[](WebKitNetworkSession*, WebKitDownload* download, gpointer) {
        ArmWebView* view = ArmWebView::fromWebView(webkit_download_get_web_view(download));
        WebKitURIRequest* request = webkit_download_get_request(download);
        const QString uri = request ? QString::fromUtf8(webkit_uri_request_get_uri(request)) : QString();
        bool subframe = false;
        // PDF, который сайт хотел показать, — в окно просмотра, а не в «Загрузки».
        if (view && view->takePdfView(uri, &subframe))
            DownloadModel::instance()->addForViewing(download, subframe);
        else
            DownloadModel::instance()->add(download);
        if (view)
            view->downloadStarted();
    }), nullptr);

    // Процессы страниц: при приближении к пределу WebKit сам чистит кэши
    // (изображения, шрифты, JIT-код). Предел не убивает страницу.
    // Раньше предел был 1 ГБ с очисткой уже с 512 МБ: вкладка YouTube
    // постоянно его превышала, WebKit выбрасывал из памяти буфер видео
    // (MSE), и воспроизведение останавливалось на несколько секунд, пока
    // видео загружалось снова. Общий расход всё равно держит бюджет
    // браузера (cgroup), а фоновые вкладки уходят в swap.
    WebKitMemoryPressureSettings* pressure = webkit_memory_pressure_settings_new();
    webkit_memory_pressure_settings_set_memory_limit(pressure, 2048);
    // Порядок важен: порог conservative должен быть ниже strict.
    webkit_memory_pressure_settings_set_strict_threshold(pressure, 0.85);
    webkit_memory_pressure_settings_set_conservative_threshold(pressure, 0.7);
    webkit_memory_pressure_settings_set_kill_threshold(pressure, 0);
    webkit_memory_pressure_settings_set_poll_interval(pressure, 5);
    m_context = GRef<WebKitWebContext>::adopt(WEBKIT_WEB_CONTEXT(g_object_new(WEBKIT_TYPE_WEB_CONTEXT,
        "memory-pressure-settings", pressure,
        nullptr)));
    webkit_memory_pressure_settings_free(pressure);
    // Модель «просмотр документов»: меньше кэша в памяти и меньше страниц в
    // кэше «назад/вперёд». Ресурсы сайтов всё равно лежат в дисковом кэше
    // на SSD, повторная загрузка с него быстрая.
    webkit_web_context_set_cache_model(m_context.get(), WEBKIT_CACHE_MODEL_DOCUMENT_BROWSER);
    webkit_web_context_set_web_process_extensions_directory(m_context.get(), extensionsDirectory().toUtf8().constData());
    rebuildIdentityRules();
    QObject::connect(SiteIdentity::instance(), &SiteIdentity::changed, this, &WebEngine::rebuildIdentityRules);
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
    // Камера и микрофон (getUserMedia) и звонки (WebRTC): доступ сайту —
    // только после разрешения пользователя (ArmWebView::onPermissionRequest).
    webkit_settings_set_enable_media_stream(m_settings.get(), TRUE);
    webkit_settings_set_enable_webrtc(m_settings.get(), TRUE);
    // Отладка сайтов: сообщения консоли страниц — в журнал (journalctl).
    if (qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_CONSOLE") == 1)
        webkit_settings_set_enable_write_console_messages_to_stdout(m_settings.get(), TRUE);
    // Кэш «назад/вперёд» держит в памяти целые страницы и при возврате
    // показывал устаревшую отрисовку (старый масштаб, белые поля). На SSD
    // страница быстро поднимается из дискового кэша.
    webkit_settings_set_enable_page_cache(m_settings.get(), FALSE);
    webkit_settings_set_javascript_can_open_windows_automatically(m_settings.get(), FALSE);
    applyUserAgent();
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

namespace {

// Сокеты TCP процесса — для журнала: всего, установленных, через локальный
// прокси (127.0.0.1). Адреса сайтов не пишутся.
QString socketSummary(int pid)
{
    QSet<QString> inodes;
    const QDir fds(QStringLiteral("/proc/%1/fd").arg(pid));
    for (const QFileInfo& fd : fds.entryInfoList(QDir::System | QDir::NoDotAndDotDot)) {
        const QString target = fd.symLinkTarget().section(QLatin1Char('/'), -1);
        if (target.startsWith(QLatin1String("socket:[")))
            inodes.insert(target.mid(8).chopped(1));
    }
    int total = 0, established = 0, proxied = 0;
    for (const char* table : { "tcp", "tcp6" }) {
        QFile f(QStringLiteral("/proc/%1/net/%2").arg(pid).arg(QLatin1String(table)));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        f.readLine();
        while (!f.atEnd()) {
            const QList<QByteArray> cols = f.readLine().simplified().split(' ');
            if (cols.size() < 10 || !inodes.contains(QString::fromLatin1(cols.at(9))))
                continue;
            ++total;
            if (cols.at(3) == "01")
                ++established;
            // 0100007F — 127.0.0.1 (порядок байтов /proc/net/tcp).
            if (cols.at(2).startsWith("0100007F") || cols.at(2).contains("0000000000000000FFFF00000100007F"))
                ++proxied;
        }
    }
    return QStringLiteral("TCP: %1, установлено %2, к локальному прокси %3").arg(total).arg(established).arg(proxied);
}

} // namespace

void WebEngine::rebuildIdentityRules()
{
    const QList<SiteIdentity::Rule> rules = SiteIdentity::instance()->effectiveRules();

    // Заголовок User-Agent: расширение веб-процесса подставляет строку
    // правила в запросы страниц этих сайтов. Новые процессы получают правила
    // при запуске, уже работающие — сообщением.
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{ss}"));
    for (const SiteIdentity::Rule& r : rules) {
        const auto id = SiteIdentity::identityFor(r.browser, r.device, r.system);
        g_variant_builder_add(&builder, "{ss}", r.host.toUtf8().constData(), id.userAgent.toUtf8().constData());
    }
    GVariant* table = g_variant_ref_sink(g_variant_builder_end(&builder));
    webkit_web_context_set_web_process_extensions_initialization_user_data(m_context.get(), table);
    webkit_web_context_send_message_to_all_extensions(m_context.get(), webkit_user_message_new("armbrowser:identities", table));
    g_variant_unref(table);

    // Скрипты страниц: navigator.* как у выбранного браузера и устройства.
    QList<WebKitUserScript*> scripts;
    for (const SiteIdentity::Rule& r : rules) {
        const auto id = SiteIdentity::identityFor(r.browser, r.device, r.system);
        const QByteArray values = QJsonDocument(QJsonArray { id.userAgent, id.platform, id.vendor, id.maxTouchPoints })
                                      .toJson(QJsonDocument::Compact);
        const QByteArray js = "(function () {\n"
                              "  const v = " + values + ";\n"
                              "  const N = Navigator.prototype;\n"
                              "  const def = (name, value) => Object.defineProperty(N, name, { get: () => value, configurable: true });\n"
                              "  def('userAgent', v[0]);\n"
                              "  def('appVersion', v[0].replace(/^Mozilla\\//, ''));\n"
                              "  def('platform', v[1]);\n"
                              "  def('vendor', v[2]);\n"
                              "  def('maxTouchPoints', v[3]);\n"
                              "})();";
        const QByteArray host = r.host.toUtf8();
        const QByteArray patterns[] = { "https://" + host + "/*", "https://*." + host + "/*", "http://" + host + "/*", "http://*." + host + "/*" };
        const char* allow[] = { patterns[0].constData(), patterns[1].constData(), patterns[2].constData(), patterns[3].constData(), nullptr };
        scripts.append(webkit_user_script_new(js.constData(), WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
            WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, allow, nullptr));
    }
    for (WebKitUserContentManager* manager : std::as_const(m_contentManagers)) {
        for (WebKitUserScript* old : std::as_const(m_identityScripts))
            webkit_user_content_manager_remove_script(manager, old);
        for (WebKitUserScript* script : std::as_const(scripts))
            webkit_user_content_manager_add_script(manager, script);
    }
    for (WebKitUserScript* old : std::as_const(m_identityScripts))
        webkit_user_script_unref(old);
    m_identityScripts = scripts;
}

void WebEngine::installIdentityScripts(WebKitUserContentManager* manager)
{
    for (WebKitUserScript* script : std::as_const(m_identityScripts))
        webkit_user_content_manager_add_script(manager, script);
    m_contentManagers.append(manager);
    g_object_weak_ref(G_OBJECT(manager), +[](gpointer data, GObject* gone) {
        static_cast<WebEngine*>(data)->m_contentManagers.removeAll(reinterpret_cast<WebKitUserContentManager*>(gone));
    }, this);
}

void WebEngine::resetNetworkProcess()
{
    const int self = int(QCoreApplication::applicationPid());
    const QDir proc(QStringLiteral("/proc"));
    for (const QString& entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        bool ok = false;
        const int pid = entry.toInt(&ok);
        if (!ok)
            continue;
        QFile comm(QStringLiteral("/proc/%1/comm").arg(pid));
        if (!comm.open(QIODevice::ReadOnly) || !comm.readAll().startsWith("WPENetworkProce"))
            continue;
        QFile stat(QStringLiteral("/proc/%1/stat").arg(pid));
        if (!stat.open(QIODevice::ReadOnly))
            continue;
        const QByteArray s = stat.readAll();
        const QList<QByteArray> fields = s.mid(s.lastIndexOf(')') + 2).split(' ');
        if (fields.size() < 2 || fields.at(1).toInt() != self)
            continue; // сетевой процесс другого экземпляра браузера
        qInfo("armbrowser: перезапуск сетевого процесса (%s)", qPrintable(socketSummary(pid)));
        ::kill(pid, SIGKILL);
    }
}

void WebEngine::applyUserAgent()
{
    if (m_settings)
        webkit_settings_set_user_agent(m_settings.get(), NetworkSettings::instance()->userAgent().toUtf8().constData());
}

void WebEngine::applyProxySettings()
{
    if (!m_session)
        return;
    auto* net = NetworkSettings::instance();
    const QString proxy = net->effectiveProxy();
    if (proxy.isEmpty()) {
        webkit_network_session_set_proxy_settings(m_session.get(), WEBKIT_NETWORK_PROXY_MODE_NO_PROXY, nullptr);
        return;
    }
    QList<QByteArray> hosts;
    for (const QString& h : net->ignoreHosts())
        hosts.append(h.toUtf8());
    QList<const char*> ptrs;
    for (const QByteArray& h : std::as_const(hosts))
        ptrs.append(h.constData());
    ptrs.append(nullptr);
    WebKitNetworkProxySettings* settings = webkit_network_proxy_settings_new(proxy.toUtf8().constData(), ptrs.data());
    webkit_network_session_set_proxy_settings(m_session.get(), WEBKIT_NETWORK_PROXY_MODE_CUSTOM, settings);
    webkit_network_proxy_settings_free(settings);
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
    // Отладка печати в Google Документах и Таблицах (вместе с
    // ARMBROWSER_DEBUG_CONSOLE=1): какие окна, фреймы, файлы и вызовы печати
    // делает страница. Только тип и сайт, без пути (в нём номер документа).
    if (qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_CONSOLE") == 1) {
        static const char kPrintProbe[] = R"JS((function () {
  const short = u => { try { const x = new URL(String(u), location.href); return x.protocol + '//' + x.host + '/' + (x.pathname.split('/')[1] || ''); } catch (e) { return String(u).slice(0, 20); } };
  const log = (...a) => console.log('DOCSPRINT', (window === top ? 'top' : 'frame'), ...a);
  const origPrint = window.print;
  window.print = function () { log('print()'); return origPrint.apply(this, arguments); };
  const origOpen = window.open;
  window.open = function (u, n, f) { const w = origOpen.apply(this, arguments); log('open', short(u || ''), 'result', w ? 'window' : 'null'); return w; };
  const origCreate = URL.createObjectURL;
  URL.createObjectURL = function (o) { log('createObjectURL', o && o.type, o && o.size); return origCreate.apply(this, arguments); };
  const desc = Object.getOwnPropertyDescriptor(HTMLIFrameElement.prototype, 'src');
  Object.defineProperty(HTMLIFrameElement.prototype, 'src', { get: desc.get, set(v) { log('iframe.src', short(v)); desc.set.call(this, v); }, configurable: true });
  for (const T of [HTMLEmbedElement, HTMLObjectElement]) {
    const k = T === HTMLObjectElement ? 'data' : 'src';
    const d = Object.getOwnPropertyDescriptor(T.prototype, k);
    if (d) Object.defineProperty(T.prototype, k, { get: d.get, set(v) { log(T.name + '.' + k, short(v)); d.set.call(this, v); }, configurable: true });
  }
  const origFetch = window.fetch;
  window.fetch = function (r) { return origFetch.apply(this, arguments).then(resp => { const t = resp.headers.get('content-type') || ''; if (!/json|javascript|css|image|font|html|protobuf|text\/plain/.test(t)) log('fetch', short(resp.url), t); return resp; }); };
  addEventListener('beforeprint', () => log('beforeprint'));
  addEventListener('afterprint', () => log('afterprint'));
})();)JS";
        static const char* const kDocs[] = { "https://docs.google.com/*", nullptr };
        WebKitUserScript* script = webkit_user_script_new(kPrintProbe, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
            WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, kDocs, nullptr);
        webkit_user_content_manager_add_script(userContent.get(), script);
        webkit_user_script_unref(script);
    }
    // Как представляться отдельным сайтам («Представление для сайтов»):
    // встроенные правила для Документов и Telegram и свои правила.
    installIdentityScripts(userContent.get());
    // Отладка вёрстки (ARMBROWSER_DEBUG_LAYOUT=1 вместе с
    // ARMBROWSER_DEBUG_CONSOLE=1): размеры области просмотра каждой
    // страницы и фрейма — в журнал. Только адрес сайта и путь, без
    // параметров: в них бывают почта и токены.
    if (qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_LAYOUT") == 1) {
        static const char kLayoutProbe[] = R"JS((function () {
  const id = (top === self ? 'top ' : 'frame ') + location.host + location.pathname;
  const el = (x, y) => {
    const e = document.elementFromPoint(x, y);
    return e ? e.tagName.toLowerCase() + (e.id ? '#' + e.id : '') : '-';
  };
  const r = (what) => {
    const d = document.documentElement;
    console.log('ARMLAYOUT', id, what, 'inner', innerWidth + 'x' + innerHeight,
      'client', d ? d.clientWidth + 'x' + d.clientHeight : '-', 'dpr', devicePixelRatio,
      'corner', el(innerWidth - 4, innerHeight - 4), 'center', el(innerWidth / 2, innerHeight / 2));
  };
  r('start');
  addEventListener('DOMContentLoaded', () => r('dom'));
  addEventListener('load', () => { r('load'); setTimeout(() => r('load+2s'), 2000); });
  addEventListener('resize', () => r('resize'));
  addEventListener('pageshow', (e) => { if (e.persisted) r('pageshow-bfcache'); });
  addEventListener('popstate', () => setTimeout(() => r('popstate'), 500));
  for (const m of ['pushState', 'replaceState']) {
    const orig = history[m];
    history[m] = function () { const v = orig.apply(this, arguments); setTimeout(() => r(m), 800); return v; };
  }
  if (top === self) {
    setInterval(() => {
      for (const f of document.querySelectorAll('iframe')) {
        const b = f.getBoundingClientRect();
        if (b.width > 200 && b.height > 200)
          console.log('ARMLAYOUT', id, 'iframe', (f.src || '').replace(/[?#].*/, ''), Math.round(b.width) + 'x' + Math.round(b.height));
      }
    }, 10000);
  }
})();)JS";
        WebKitUserScript* script = webkit_user_script_new(kLayoutProbe, WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
            WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, nullptr, nullptr);
        webkit_user_content_manager_add_script(userContent.get(), script);
        webkit_user_script_unref(script);
    }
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
