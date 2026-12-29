// SPDX-License-Identifier: BSD-2-Clause
/*
 * Copyright (C) 2018, 2019, 2024 Igalia S.L.
 * Copyright (C) 2026 armbrowser contributors
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "ArmWebView.h"

#include "WebEngine.h"
#include "adblock/AdBlocker.h"
#include "browser/Printing.h"
#include "browser/DownloadModel.h"
#include "browser/SiteIdentity.h"
#include "browser/SitePermissions.h"
#include "browser/UrlUtils.h"

#include <KConfigGroup>
#include <KSharedConfig>

#include <QDateTime>
#include <QSet>
#include <memory>
#include <dlfcn.h>
#include <QStandardPaths>
#include <QRegularExpression>
#include <QFile>
#include <QDir>
#include <QGuiApplication>
#include <QLocale>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QRunnable>
#include <QSGSimpleTextureNode>
#include <libsoup/soup.h>

// --- ScriptDialogRequest ----------------------------------------------------

ScriptDialogRequest::ScriptDialogRequest(WebKitScriptDialog* dialog, QObject* parent)
    : QObject(parent)
    , m_dialog(webkit_script_dialog_ref(dialog))
{
}

ScriptDialogRequest::~ScriptDialogRequest()
{
    finish();
}

ScriptDialogRequest::Kind ScriptDialogRequest::kind() const
{
    if (!m_dialog)
        return Alert;
    switch (webkit_script_dialog_get_dialog_type(m_dialog)) {
    case WEBKIT_SCRIPT_DIALOG_CONFIRM:
        return Confirm;
    case WEBKIT_SCRIPT_DIALOG_PROMPT:
        return Prompt;
    case WEBKIT_SCRIPT_DIALOG_BEFORE_UNLOAD_CONFIRM:
        return BeforeUnload;
    case WEBKIT_SCRIPT_DIALOG_ALERT:
    default:
        return Alert;
    }
}

QString ScriptDialogRequest::message() const
{
    return m_dialog ? QString::fromUtf8(webkit_script_dialog_get_message(m_dialog)) : QString();
}

QString ScriptDialogRequest::defaultText() const
{
    if (!m_dialog || kind() != Prompt)
        return {};
    return QString::fromUtf8(webkit_script_dialog_prompt_get_default_text(m_dialog));
}

void ScriptDialogRequest::accept(const QString& text)
{
    if (!m_dialog)
        return;
    switch (kind()) {
    case Confirm:
    case BeforeUnload:
        webkit_script_dialog_confirm_set_confirmed(m_dialog, TRUE);
        break;
    case Prompt:
        webkit_script_dialog_prompt_set_text(m_dialog, text.toUtf8().constData());
        break;
    case Alert:
        break;
    }
    finish();
}

void ScriptDialogRequest::reject()
{
    if (!m_dialog)
        return;
    if (kind() == Confirm || kind() == BeforeUnload)
        webkit_script_dialog_confirm_set_confirmed(m_dialog, FALSE);
    finish();
}

void ScriptDialogRequest::finish()
{
    if (!m_dialog)
        return;
    webkit_script_dialog_close(m_dialog);
    webkit_script_dialog_unref(m_dialog);
    m_dialog = nullptr;
    deleteLater();
}

// --- FileChooserRequest -----------------------------------------------------

FileChooserRequest::FileChooserRequest(WebKitFileChooserRequest* request, QObject* parent)
    : QObject(parent)
    , m_request(request)
{
}

FileChooserRequest::~FileChooserRequest()
{
    cancel();
}

bool FileChooserRequest::multiple() const
{
    return webkit_file_chooser_request_get_select_multiple(m_request.get());
}

QStringList FileChooserRequest::nameFilters() const
{
    QStringList filters;
    if (const char* const* mimeTypes = webkit_file_chooser_request_get_mime_types(m_request.get())) {
        QStringList patterns;
        for (auto* it = mimeTypes; *it; ++it)
            patterns << QString::fromUtf8(*it);
        if (!patterns.isEmpty())
            filters << QStringLiteral("(%1)").arg(patterns.join(QLatin1Char(' ')));
    }
    return filters;
}

void FileChooserRequest::select(const QList<QUrl>& files)
{
    if (m_done)
        return;
    m_done = true;
    QList<QByteArray> paths;
    for (const QUrl& url : files)
        paths << url.toLocalFile().toUtf8();
    std::vector<const char*> argv;
    for (const QByteArray& p : paths)
        argv.push_back(p.constData());
    argv.push_back(nullptr);
    webkit_file_chooser_request_select_files(m_request.get(), argv.data());
    deleteLater();
}

void FileChooserRequest::cancel()
{
    if (m_done)
        return;
    m_done = true;
    webkit_file_chooser_request_cancel(m_request.get());
    deleteLater();
}

// --- PermissionRequest ------------------------------------------------------

PermissionRequest::PermissionRequest(WebKitPermissionRequest* request, const QString& site, QObject* parent)
    : QObject(parent)
    , m_request(request)
    , m_site(site)
{
    auto* media = WEBKIT_USER_MEDIA_PERMISSION_REQUEST(request);
    m_display = webkit_user_media_permission_is_for_display_device(media);
    m_camera = !m_display && webkit_user_media_permission_is_for_video_device(media);
    m_microphone = webkit_user_media_permission_is_for_audio_device(media);
}

PermissionRequest::~PermissionRequest()
{
    finish(false, false);
}

void PermissionRequest::allow(bool remember)
{
    finish(true, remember);
}

void PermissionRequest::deny(bool remember)
{
    finish(false, remember);
}

void PermissionRequest::finish(bool allow, bool remember)
{
    if (!m_request)
        return;
    if (remember) {
        auto* permissions = SitePermissions::instance();
        if (m_camera)
            permissions->remember(m_site, QStringLiteral("camera"), allow);
        if (m_microphone)
            permissions->remember(m_site, QStringLiteral("microphone"), allow);
        if (m_display)
            permissions->remember(m_site, QStringLiteral("display"), allow);
    }
    if (allow)
        webkit_permission_request_allow(m_request.get());
    else
        webkit_permission_request_deny(m_request.get());
    m_request = nullptr;
    Q_EMIT finished();
    deleteLater();
}

// --- ArmWebView -------------------------------------------------------------

ArmWebView::ArmWebView(QQuickItem* parent)
    : QQuickItem(parent)
{
    setFlag(ItemHasContents, true);
    setFlag(ItemIsFocusScope, true);
    setActiveFocusOnTab(true);
    setAcceptedMouseButtons(Qt::AllButtons);
    setAcceptHoverEvents(true);
    setAcceptTouchEvents(true);
    connect(this, &QQuickItem::windowChanged, this, &ArmWebView::onWindowChanged);
}

ArmWebView::~ArmWebView()
{
    for (WebKitWebResource* resource : std::as_const(m_trackedResources)) {
        g_signal_handlers_disconnect_by_data(resource, this);
        g_object_unref(resource);
    }
    m_trackedResources.clear();
    m_waitingResources.clear();
    if (!m_webView)
        return;
    g_object_set_data(G_OBJECT(m_webView.get()), "armbrowser-view", nullptr);
    g_signal_handlers_disconnect_by_data(m_webView.get(), this);
    if (auto* view = wpeView()) {
        arm_view_qt_detach_host(view);
        if (auto* toplevel = wpe_view_get_toplevel(WPE_VIEW(view)))
            arm_toplevel_qt_set_client(ARM_TOPLEVEL_QT(toplevel), nullptr);

        // GL-текстуру можно удалить только в потоке отрисовки.
        if (auto* win = window()) {
            class ReleaseJob : public QRunnable {
            public:
                explicit ReleaseJob(ArmViewQt* v)
                    : m_view(WPE_VIEW(v)) { }
                void run() override { arm_view_qt_invalidate_rendering(ARM_VIEW_QT(m_view.get())); }

            private:
                GRef<WPEView> m_view;
            };
            win->scheduleRenderJob(new ReleaseJob(view), QQuickWindow::NoStage);
        }
    }
}

ArmViewQt* ArmWebView::wpeView() const
{
    if (!m_webView)
        return nullptr;
    WPEView* view = webkit_web_view_get_wpe_view(m_webView.get());
    return ARM_IS_VIEW_QT(view) ? ARM_VIEW_QT(view) : nullptr;
}

void ArmWebView::componentComplete()
{
    QQuickItem::componentComplete();
    m_componentComplete = true;
    tryCreateWebView();
}

void ArmWebView::onWindowChanged(QQuickWindow* win)
{
    Q_EMIT screenScaleChanged();
    disconnect(m_sceneGraphConnection);
    m_sceneGraphReady = false;
    if (!win)
        return;

    connect(win, &QQuickWindow::sceneGraphInvalidated, this, &ArmWebView::invalidateSceneGraph, Qt::DirectConnection);
    // Окно перенесли на другой монитор: у страницы меняются screen.* и масштаб.
    connect(win, &QWindow::screenChanged, this, [this] {
        if (auto* view = wpeView()) {
            if (auto* toplevel = wpe_view_get_toplevel(WPE_VIEW(view)))
                wpe_toplevel_screen_changed(toplevel);
        }
        updateScale();
    });
    connect(win, &QQuickWindow::activeChanged, this, &ArmWebView::updateToplevelState);
    connect(win, &QQuickWindow::windowStateChanged, this, &ArmWebView::updateToplevelState);

    if (win->isSceneGraphInitialized()) {
        m_sceneGraphReady = true;
        tryCreateWebView();
    } else {
        m_sceneGraphConnection = connect(win, &QQuickWindow::sceneGraphInitialized, this, [this] {
            m_sceneGraphReady = true;
            tryCreateWebView();
        }, Qt::QueuedConnection);
    }
}

void ArmWebView::tryCreateWebView()
{
    if (m_webView || !m_componentComplete || !m_sceneGraphReady || !window())
        return;

    bool adopted = false;
    if (m_adopt) {
        m_webView = m_adopt->take();
        m_adopt->deleteLater();
        m_adopt = nullptr;
        adopted = static_cast<bool>(m_webView);
    }
    if (!m_webView)
        m_webView = GRef<WebKitWebView>::adopt(WebEngine::instance()->createWebView());
    if (!m_webView) {
        qWarning("ArmWebView: не удалось создать веб-вид");
        return;
    }

    auto* view = wpeView();
    if (!view) {
        qWarning("ArmWebView: веб-вид создан не на дисплее armbrowser");
        m_webView = nullptr;
        return;
    }

    if (auto* toplevel = wpe_view_get_toplevel(WPE_VIEW(view))) {
        arm_toplevel_qt_set_client(ARM_TOPLEVEL_QT(toplevel), this);
    }
    arm_view_qt_set_input_scale(view, m_zoom);
    resizeToplevel();
    updateScale();

    GErrorPtr error;
    if (!arm_view_qt_initialize_rendering(view, this, error.out())) {
        qWarning("ArmWebView: %s", error.message());
        m_webView = nullptr;
        return;
    }
    m_renderingInitialized = true;

    connectSignals();
    updateMapping();
    updateToplevelState();

    if (!adopted) {
        if (!m_pendingUrl.isEmpty())
            webkit_web_view_load_uri(m_webView.get(), m_pendingUrl.toString(QUrl::FullyEncoded).toUtf8().constData());
        else if (!m_pendingHtml.isEmpty())
            webkit_web_view_load_html(m_webView.get(), m_pendingHtml.toUtf8().constData(), m_pendingBaseUrl.toString().toUtf8().constData());
    }
    m_pendingHtml.clear();

    Q_EMIT webViewReadyChanged();
    Q_EMIT urlChanged();
    Q_EMIT titleChanged();
    Q_EMIT historyChanged();
}

void ArmWebView::connectSignals()
{
    auto* wv = m_webView.get();
    // По веб-виду загрузки (WebEngine) находится вкладка, которая её начала.
    g_object_set_data(G_OBJECT(wv), "armbrowser-view", this);
    g_signal_connect_swapped(wv, "notify::uri", G_CALLBACK(onNotifyUri), this);
    g_signal_connect_swapped(wv, "notify::title", G_CALLBACK(onNotifyTitle), this);
    g_signal_connect_swapped(wv, "notify::estimated-load-progress", G_CALLBACK(onNotifyProgress), this);
    g_signal_connect_swapped(wv, "notify::is-loading", G_CALLBACK(onNotifyLoading), this);
    g_signal_connect_swapped(wv, "notify::is-playing-audio", G_CALLBACK(onNotifyAudio), this);
    g_signal_connect_swapped(wv, "notify::is-muted", G_CALLBACK(onNotifyMuted), this);
    g_signal_connect_swapped(wv, "notify::zoom-level", G_CALLBACK(onNotifyZoom), this);
    g_signal_connect(wv, "load-changed", G_CALLBACK(onLoadChanged), this);
    g_signal_connect(wv, "load-failed", G_CALLBACK(onLoadFailed), this);
    g_signal_connect(wv, "load-failed-with-tls-errors", G_CALLBACK(onLoadFailedWithTlsErrors), this);
    g_signal_connect(wv, "create", G_CALLBACK(onCreate), this);
    g_signal_connect(wv, "ready-to-show", G_CALLBACK(onReadyToShow), this);
    g_signal_connect(wv, "close", G_CALLBACK(onClose), this);
    g_signal_connect(wv, "script-dialog", G_CALLBACK(onScriptDialog), this);
    g_signal_connect(wv, "run-file-chooser", G_CALLBACK(onFileChooser), this);
    g_signal_connect(wv, "mouse-target-changed", G_CALLBACK(onMouseTargetChanged), this);
    g_signal_connect(wv, "web-process-terminated", G_CALLBACK(onWebProcessTerminated), this);
    g_signal_connect(wv, "user-message-received", G_CALLBACK(onUserMessage), this);
    g_signal_connect(wv, "decide-policy", G_CALLBACK(onDecidePolicy), this);
    g_signal_connect(wv, "context-menu", G_CALLBACK(onContextMenu), this);
    g_signal_connect(wv, "permission-request", G_CALLBACK(onPermissionRequest), this);
    g_signal_connect_swapped(wv, "notify::camera-capture-state", G_CALLBACK(onNotifyCapture), this);
    // window.print() — сигнал патча движка 0010 (в старом движке его нет).
    if (g_signal_lookup("print-requested", WEBKIT_TYPE_WEB_VIEW)) {
        g_signal_connect(wv, "print-requested", G_CALLBACK(+[](WebKitWebView* webView, ArmWebView* self) -> gboolean {
            // Сайт загрузил PDF в скрытый фрейм и печатает этот фрейм. PDF уже
            // открыт в окне просмотра с диалогом печати, а во фрейме пусто —
            // второй диалог для пустой страницы не нужен.
            // Сайт сдался ждать просмотрщик PDF и печатает страницу — PDF уже
            // напечатан из окна просмотра.
            if (self->m_skipNextPagePrint && QDateTime::currentMSecsSinceEpoch() < self->m_skipNextPagePrintUntilMs) {
                self->m_skipNextPagePrint = false;
                qInfo("armbrowser: печать страницы после PDF для печати — пропущена");
                Printing::finishPrintRequest(webView);
                return TRUE;
            }
            if (QDateTime::currentMSecsSinceEpoch() - self->m_lastFramePdfMs < 30000) {
                qInfo("armbrowser: печать фрейма с PDF — печатает окно просмотра");
                Printing::finishPrintRequest(webView);
                return TRUE;
            }
            qInfo("armbrowser: страница %s вызвала печать", qPrintable(self->url().host()));
            Q_EMIT self->printRequested();
            return TRUE;
        }), this);
    }
    // Ответы на запросы страницы: по ним видно, что соединение с сайтом живо.
    g_signal_connect(wv, "resource-load-started", G_CALLBACK(+[](WebKitWebView*, WebKitWebResource* resource, WebKitURIRequest*, ArmWebView* self) {
        self->trackResource(resource);
    }), this);
    if (!m_stallTimer) {
        m_stallTimer = new QTimer(this);
        m_stallTimer->setInterval(5000);
        connect(m_stallTimer, &QTimer::timeout, this, &ArmWebView::checkNetworkStall);
        m_stallTimer->start();
    }
    g_signal_connect_swapped(wv, "notify::is-web-process-responsive", G_CALLBACK(+[](ArmWebView* self) {
        Q_EMIT self->webProcessResponsiveChanged();
    }), this);
    g_signal_connect_swapped(wv, "notify::microphone-capture-state", G_CALLBACK(onNotifyCapture), this);
    g_signal_connect_swapped(wv, "notify::display-capture-state", G_CALLBACK(onNotifyCapture), this);
}

// --- Свойства ---------------------------------------------------------------

QUrl ArmWebView::url() const
{
    if (!m_webView)
        return m_pendingUrl;
    const char* uri = webkit_web_view_get_uri(m_webView.get());
    return uri ? QUrl(QString::fromUtf8(uri)) : m_pendingUrl;
}

void ArmWebView::setUrl(const QUrl& url)
{
    m_pendingUrl = url;
    if (m_webView && !url.isEmpty())
        webkit_web_view_load_uri(m_webView.get(), url.toString(QUrl::FullyEncoded).toUtf8().constData());
    else
        Q_EMIT urlChanged();
}

QString ArmWebView::title() const
{
    return m_webView ? QString::fromUtf8(webkit_web_view_get_title(m_webView.get())) : QString();
}

bool ArmWebView::isLoading() const
{
    return m_webView && webkit_web_view_is_loading(m_webView.get());
}

int ArmWebView::loadProgress() const
{
    return m_webView ? qRound(webkit_web_view_get_estimated_load_progress(m_webView.get()) * 100) : 0;
}

bool ArmWebView::canGoBack() const
{
    return m_webView && webkit_web_view_can_go_back(m_webView.get());
}

bool ArmWebView::canGoForward() const
{
    return m_webView && webkit_web_view_can_go_forward(m_webView.get());
}

bool ArmWebView::isPlayingAudio() const
{
    return m_webView && webkit_web_view_is_playing_audio(m_webView.get());
}

bool ArmWebView::isMuted() const
{
    return m_webView && webkit_web_view_get_is_muted(m_webView.get());
}

bool ArmWebView::isCapturingMedia() const
{
    if (!m_webView)
        return false;
    auto* wv = m_webView.get();
    return webkit_web_view_get_camera_capture_state(wv) != WEBKIT_MEDIA_CAPTURE_STATE_NONE
        || webkit_web_view_get_microphone_capture_state(wv) != WEBKIT_MEDIA_CAPTURE_STATE_NONE
        || webkit_web_view_get_display_capture_state(wv) != WEBKIT_MEDIA_CAPTURE_STATE_NONE;
}

void ArmWebView::setMuted(bool muted)
{
    if (m_webView)
        webkit_web_view_set_is_muted(m_webView.get(), muted);
}

double ArmWebView::screenScale() const
{
    return window() ? window()->effectiveDevicePixelRatio() : 1.0;
}

double ArmWebView::zoomFactor() const
{
    return m_zoom;
}

// Масштаб запоминается для сайта (как в Firefox): 110 % на одной странице
// сайта действует и на остальных его страницах, и после перезапуска.
// Сайт — регистрируемый домен (vk.ru для app.workspace.vk.ru и
// biz.vk.ru): разделы одного сервиса часто живут на разных поддоменах, и
// при переходе между ними масштаб не должен скакать.
static QString zoomHostKey(const QUrl& url)
{
    QString host = url.host().toLower();
    if (host.startsWith(QLatin1String("www.")))
        host.remove(0, 4);
    return host;
}

static QString zoomSiteKey(const QUrl& url)
{
    const QString host = url.host().toLower();
    if (host.isEmpty())
        return {};
    const QByteArray utf8 = host.toUtf8();
    if (const char* base = soup_tld_get_base_domain(utf8.constData(), nullptr))
        return QString::fromUtf8(base);
    return zoomHostKey(url); // IP-адрес, localhost
}

static double siteZoom(const QUrl& url)
{
    const QString key = zoomSiteKey(url);
    if (key.isEmpty())
        return 1.0;
    const KConfigGroup group(KSharedConfig::openStateConfig(), QStringLiteral("SiteZoom"));
    if (group.hasKey(key))
        return group.readEntry(key, 1.0);
    // Записи прошлых версий — по имени хоста.
    return group.readEntry(zoomHostKey(url), 1.0);
}

static void storeSiteZoom(const QUrl& url, double zoom)
{
    const QString key = zoomSiteKey(url);
    if (key.isEmpty())
        return;
    KConfigGroup group(KSharedConfig::openStateConfig(), QStringLiteral("SiteZoom"));
    const QString legacy = zoomHostKey(url);
    if (legacy != key)
        group.deleteEntry(legacy);
    if (qFuzzyCompare(zoom, 1.0))
        group.deleteEntry(key);
    else
        group.writeEntry(key, zoom);
    group.sync();
}

static bool debugLayout()
{
    static const bool enabled = qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_LAYOUT") == 1;
    return enabled;
}

void ArmWebView::applyZoomFor(const QUrl& url, const char* reason)
{
    const double zoom = siteZoom(url);
    if (debugLayout())
        qInfo("ARMZOOM %s %s%s current %.2f site %.2f", reason, qPrintable(url.host()), qPrintable(url.path()), m_zoom, zoom);
    applyZoom(zoom);
}

void ArmWebView::applySiteZoom()
{
    const char* uri = m_webView ? webkit_web_view_get_uri(m_webView.get()) : nullptr;
    applyZoomFor(QUrl(QString::fromUtf8(uri ? uri : "")), "current");
}

// Масштаб страницы — как в Chrome, через масштаб вида, а не через «масштаб
// страницы» WebKit: страница получает плотность пикселей «масштаб окна ×
// масштаб сайта» и область просмотра, уменьшенную во столько же раз.
// Масштаб WebKit хранится у каждого фрейма отдельно и в 2.54 расходился
// у скрытых фреймов (VK WorkSpace: раздел, показанный после перерыва,
// нарисован меньше, чем разложен, — белые поля). Масштаб вида общий для
// страницы и всех её фреймов, расходиться нечему.
void ArmWebView::applyZoom(double zoom)
{
    zoom = qBound(0.3, zoom, 5.0);
    if (qFuzzyCompare(zoom, m_zoom))
        return;
    m_zoom = zoom;
    if (auto* view = wpeView())
        arm_view_qt_set_input_scale(view, m_zoom);
    updateScale();
    resizeToplevel();
    Q_EMIT zoomFactorChanged();
}

QSize ArmWebView::viewSize() const
{
    return QSize(qMax(1, qRound(m_size.width() / m_zoom)), qMax(1, qRound(m_size.height() / m_zoom)));
}

void ArmWebView::resizeToplevel()
{
    auto* view = wpeView();
    if (!view || !m_size.isValid())
        return;
    if (auto* toplevel = wpe_view_get_toplevel(WPE_VIEW(view))) {
        const QSize size = viewSize();
        wpe_toplevel_resize(toplevel, size.width(), size.height());
    }
}

void ArmWebView::setZoomFactor(double factor)
{
    if (!m_webView)
        return;
    factor = qBound(0.3, factor, 5.0);
    applyZoom(factor);
    storeSiteZoom(url(), factor);
}

void ArmWebView::setActive(bool active)
{
    if (m_active == active)
        return;
    m_active = active;
    updateMapping();
    updateToplevelState();
    update();
    Q_EMIT activeChanged();
}

void ArmWebView::setAdoptHandle(WebViewHandle* handle)
{
    if (m_webView) {
        qWarning("ArmWebView.adopt можно задать только при создании");
        return;
    }
    m_adopt = handle;
}

void ArmWebView::updateMapping()
{
    auto* view = wpeView();
    if (!view)
        return;
    WPEView* wpe = WPE_VIEW(view);
    const bool shown = m_active && isVisible();
    if (shown) {
        wpe_view_set_visible(wpe, TRUE);
        if (!wpe_view_get_mapped(wpe))
            wpe_view_map(wpe);
    } else {
        if (wpe_view_get_mapped(wpe))
            wpe_view_unmap(wpe);
        wpe_view_set_visible(wpe, FALSE);
    }
}

// --- Навигация --------------------------------------------------------------

void ArmWebView::goBack()
{
    if (m_webView)
        webkit_web_view_go_back(m_webView.get());
}

void ArmWebView::goForward()
{
    if (m_webView)
        webkit_web_view_go_forward(m_webView.get());
}

void ArmWebView::reload()
{
    if (m_webView)
        webkit_web_view_reload(m_webView.get());
}

void ArmWebView::trackResource(WebKitWebResource* resource)
{
    if (!resource || m_trackedResources.contains(resource))
        return;
    g_object_ref(resource);
    m_trackedResources.insert(resource);
    m_waitingResources.insert(resource, QDateTime::currentMSecsSinceEpoch());
    g_signal_connect(resource, "notify::response", G_CALLBACK(+[](WebKitWebResource* r, GParamSpec*, ArmWebView* self) {
        self->m_waitingResources.remove(r);
        self->m_lastNetworkActivityMs = QDateTime::currentMSecsSinceEpoch();
        WebKitURIResponse* response = webkit_web_resource_get_response(r);
        const char* mime = response ? webkit_uri_response_get_mime_type(response) : nullptr;
        if (g_strcmp0(mime, "application/pdf") == 0 && self->m_webView
            && g_strcmp0(webkit_web_resource_get_uri(r), webkit_web_view_get_uri(self->m_webView.get())) != 0) {
            // PDF загружен страницей как ресурс (fetch, <embed>, <object>), а
            // не во фрейм. Так печатают Google Документы для Chrome: ждут
            // сигнала от встроенного просмотрщика PDF, которого здесь нет, и
            // через несколько минут печатают саму страницу. Для сайтов
            // печати PDF забираем сами — в окно просмотра с диалогом печати.
            const QString pageHost = self->url().host();
            const bool printSite = isPrintFrameSite(pageHost);
            qInfo("armbrowser: PDF среди ресурсов страницы: %s на %s%s", qPrintable(UrlUtils::originForLog(QString::fromUtf8(webkit_web_resource_get_uri(r)))),
                qPrintable(pageHost), printSite ? " — в окно просмотра для печати" : "");
            if (printSite)
                g_object_set_data(G_OBJECT(r), "armbrowser-print-pdf", GINT_TO_POINTER(1));
        }
    }), this);
    auto done = +[](WebKitWebResource* r, gpointer, ArmWebView* self) {
        self->m_lastNetworkActivityMs = QDateTime::currentMSecsSinceEpoch();
        self->untrackResource(r);
    };
    g_signal_connect(resource, "finished", G_CALLBACK(+[](WebKitWebResource* r, ArmWebView* self) {
        self->m_lastNetworkActivityMs = QDateTime::currentMSecsSinceEpoch();
        if (g_object_get_data(G_OBJECT(r), "armbrowser-print-pdf"))
            self->openResourcePdfForPrinting(r);
        self->untrackResource(r);
    }), this);
    g_signal_connect(resource, "failed", G_CALLBACK(done), this);
}

bool ArmWebView::isPrintFrameSite(const QString& host)
{
    static const QStringList hosts = [] {
        QStringList list { QStringLiteral("docs.google.com") };
        // Для проверки на локальном сервере.
        list += qEnvironmentVariable("ARMBROWSER_PRINT_FRAME_HOSTS").split(QLatin1Char(','), Qt::SkipEmptyParts);
        return list;
    }();
    return hosts.contains(host);
}

void ArmWebView::openResourcePdfForPrinting(WebKitWebResource* resource)
{
    struct Job {
        QPointer<ArmWebView> view;
        QString title;
    };
    // Один и тот же PDF может прийти дважды: ответом fetch и тем же файлом
    // через blob: для <embed> — второе окно не нужно.
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastResourcePdfMs < 20000 || now - m_lastFramePdfMs < 20000)
        return; // уже открыт через фрейм
    m_lastResourcePdfMs = now;
    auto* job = new Job { this, title() };
    m_skipNextPagePrint = true;
    m_skipNextPagePrintUntilMs = QDateTime::currentMSecsSinceEpoch() + 15 * 60 * 1000;
    webkit_web_resource_get_data(resource, nullptr, +[](GObject* source, GAsyncResult* result, gpointer data) {
        std::unique_ptr<Job> job(static_cast<Job*>(data));
        gsize size = 0;
        guchar* bytes = webkit_web_resource_get_data_finish(WEBKIT_WEB_RESOURCE(source), result, &size, nullptr);
        if (!bytes || !size) {
            g_free(bytes);
            if (job->view)
                job->view->m_skipNextPagePrint = false;
            return;
        }
        QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/pdf");
        QDir().mkpath(dir);
        QString name = job->title.trimmed();
        name.replace(QRegularExpression(QStringLiteral("[/\\\\:*?\"<>|]+")), QStringLiteral(" "));
        if (name.isEmpty())
            name = QStringLiteral("document");
        QFile file(QDir(dir).filePath(name.left(100) + QStringLiteral(".pdf")));
        const bool ok = file.open(QIODevice::WriteOnly) && file.write(reinterpret_cast<const char*>(bytes), qint64(size)) == qint64(size);
        g_free(bytes);
        file.close();
        if (ok)
            Q_EMIT DownloadModel::instance()->pdfReady(file.fileName(), name, true);
    }, job);
}

void ArmWebView::untrackResource(WebKitWebResource* resource)
{
    if (!m_trackedResources.remove(resource))
        return;
    m_waitingResources.remove(resource);
    g_signal_handlers_disconnect_by_data(resource, this);
    // Освобождаем после выхода из обработчика сигнала самого ресурса.
    QTimer::singleShot(0, [resource] { g_object_unref(resource); });
}

void ArmWebView::checkNetworkStall()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    constexpr qint64 kStallMs = 30000;
    qint64 oldest = now;
    for (qint64 started : std::as_const(m_waitingResources))
        oldest = qMin(oldest, started);
    const int waiting = m_waitingResources.size();
    // Давно ждут ответа, ни одного ответа за полминуты, и это не одинокий
    // «долгий опрос» мессенджера: страница грузится или ждут несколько.
    const bool stalled = waiting > 0 && now - oldest > kStallMs && now - m_lastNetworkActivityMs > kStallMs
        && (isLoading() || waiting >= 2);
    if (stalled == m_networkStalled)
        return;
    m_networkStalled = stalled;
    if (stalled)
        qInfo("armbrowser: %s — запросы без ответа: %d, самый старый %lld с", qPrintable(url().host()), waiting, (now - oldest) / 1000);
    Q_EMIT networkStalledChanged();
}

void ArmWebView::resetNetwork()
{
    WebEngine::instance()->resetNetworkProcess();
    m_waitingResources.clear();
    m_lastNetworkActivityMs = QDateTime::currentMSecsSinceEpoch();
    if (m_networkStalled) {
        m_networkStalled = false;
        Q_EMIT networkStalledChanged();
    }
    QTimer::singleShot(1500, this, [this] { reload(); });
}

bool ArmWebView::isWebProcessResponsive() const
{
    return !m_webView || webkit_web_view_get_is_web_process_responsive(m_webView.get());
}

void ArmWebView::restartWebProcess()
{
    if (!m_webView)
        return;
    qInfo("armbrowser: перезапуск зависшего процесса страницы %s", qPrintable(url().host()));
    // Процесс завершается; страница перезагрузится в новом процессе
    // (обработчик web-process-terminated в TabPage).
    webkit_web_view_terminate_web_process(m_webView.get());
}

void ArmWebView::reloadBypassCache()
{
    if (m_webView)
        webkit_web_view_reload_bypass_cache(m_webView.get());
}

void ArmWebView::stop()
{
    if (m_webView)
        webkit_web_view_stop_loading(m_webView.get());
}

void ArmWebView::loadHtml(const QString& html, const QUrl& baseUrl)
{
    if (m_webView) {
        webkit_web_view_load_html(m_webView.get(), html.toUtf8().constData(), baseUrl.toString().toUtf8().constData());
        return;
    }
    m_pendingHtml = html;
    m_pendingBaseUrl = baseUrl;
}

namespace {
struct JsCallback {
    QJSValue callback;
    QPointer<ArmWebView> view;
};
}

QString ArmWebView::siteName() const
{
    const QStringList labels = url().host().toLower().split(QLatin1Char('.'), Qt::SkipEmptyParts);
    if (labels.size() <= 2)
        return labels.join(QLatin1Char('.'));
    static const QSet<QString> secondLevel { QStringLiteral("com"), QStringLiteral("net"), QStringLiteral("org"),
        QStringLiteral("co"), QStringLiteral("gov"), QStringLiteral("edu"), QStringLiteral("ac"),
        QStringLiteral("msk"), QStringLiteral("spb") };
    const int keep = secondLevel.contains(labels.at(labels.size() - 2)) ? 3 : 2;
    return labels.mid(labels.size() - keep).join(QLatin1Char('.'));
}

void ArmWebView::clearSiteData()
{
    if (!m_webView)
        return;
    const QString site = siteName();
    if (site.isEmpty())
        return;
    WebKitNetworkSession* session = webkit_web_view_get_network_session(m_webView.get());
    WebKitWebsiteDataManager* manager = webkit_network_session_get_website_data_manager(session);
    struct Job {
        QPointer<ArmWebView> view;
        QString site;
        WebKitWebsiteDataManager* manager;
    };
    webkit_website_data_manager_fetch(manager, WEBKIT_WEBSITE_DATA_ALL, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer userData) {
            std::unique_ptr<Job> job(static_cast<Job*>(userData));
            GList* all = webkit_website_data_manager_fetch_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, nullptr);
            GList* matching = nullptr;
            int records = 0;
            for (GList* l = all; l; l = l->next) {
                auto* data = static_cast<WebKitWebsiteData*>(l->data);
                const QString name = QString::fromUtf8(webkit_website_data_get_name(data)).toLower();
                if (name == job->site || name.endsWith(QLatin1Char('.') + job->site)) {
                    matching = g_list_prepend(matching, webkit_website_data_ref(data));
                    ++records;
                }
            }
            g_list_free_full(all, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
            qInfo("armbrowser: удаление данных сайта %s: записей %d", qPrintable(job->site), records);
            if (!matching) {
                if (job->view)
                    Q_EMIT job->view->siteDataCleared(job->site, 0);
                return;
            }
            auto* again = new Job { job->view, job->site, job->manager };
            webkit_website_data_manager_remove(WEBKIT_WEBSITE_DATA_MANAGER(object), WEBKIT_WEBSITE_DATA_ALL, matching, nullptr,
                [](GObject* object, GAsyncResult* result, gpointer userData) {
                    std::unique_ptr<Job> job(static_cast<Job*>(userData));
                    webkit_website_data_manager_remove_finish(WEBKIT_WEBSITE_DATA_MANAGER(object), result, nullptr);
                    if (ArmWebView* view = job->view.data()) {
                        Q_EMIT view->siteDataCleared(job->site, 1);
                        if (view->m_webView)
                            webkit_web_view_reload_bypass_cache(view->m_webView.get());
                    }
                }, again);
            g_list_free_full(matching, reinterpret_cast<GDestroyNotify>(webkit_website_data_unref));
        }, new Job { this, site, manager });
}

void ArmWebView::probePage(int timeoutMs)
{
    if (!m_webView || m_probePending)
        return;
    m_probePending = true;
    const quint64 id = ++m_probeId;
    struct Probe {
        QPointer<ArmWebView> view;
        quint64 id;
    };
    webkit_web_view_evaluate_javascript(m_webView.get(), "0", -1, nullptr, nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer userData) {
            std::unique_ptr<Probe> probe(static_cast<Probe*>(userData));
            GErrorPtr error;
            if (JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, error.out()))
                g_object_unref(value);
            ArmWebView* self = probe->view.data();
            if (!self || probe->id != self->m_probeId)
                return;
            self->m_probePending = false;
            if (!self->m_pageAnswering) {
                qInfo("armbrowser: страница %s снова отвечает", qPrintable(self->url().host()));
                self->m_pageAnswering = true;
                Q_EMIT self->pageAnsweringChanged();
            } else {
                Q_EMIT self->pageAnsweringChanged(); // ответ получен — для проверяющего
            }
        }, new Probe { this, id });
    QTimer::singleShot(timeoutMs, this, [this, id, timeoutMs] {
        if (!m_probePending || id != m_probeId || !m_pageAnswering)
            return;
        qInfo("armbrowser: страница %s не выполнила проверку за %d с", qPrintable(url().host()), timeoutMs / 1000);
        m_pageAnswering = false;
        Q_EMIT pageAnsweringChanged();
    });
}

void ArmWebView::runJavaScript(const QString& script, const QJSValue& callback)
{
    if (!m_webView)
        return;
    auto* data = new JsCallback { callback, this };
    const QByteArray utf8 = script.toUtf8();
    webkit_web_view_evaluate_javascript(m_webView.get(), utf8.constData(), utf8.size(), nullptr, nullptr, nullptr,
        [](GObject* object, GAsyncResult* result, gpointer userData) {
            std::unique_ptr<JsCallback> data(static_cast<JsCallback*>(userData));
            GErrorPtr error;
            JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, error.out());
            if (!value) {
                qWarning("JavaScript: %s", error.message());
                return;
            }
            if (data->view && data->callback.isCallable()) {
                QJSValue arg;
                if (QQmlEngine* engine = qmlEngine(data->view.data())) {
                    if (jsc_value_is_string(value) || jsc_value_is_number(value) || jsc_value_is_boolean(value)) {
                        char* json = jsc_value_to_json(value, 0);
                        arg = engine->toScriptValue(QString::fromUtf8(json));
                        g_free(json);
                    }
                }
                data->callback.call({ arg });
            }
            g_object_unref(value);
        },
        data);
}

// --- Отрисовка --------------------------------------------------------------

void ArmWebView::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry)
{
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    const QSize size = newGeometry.size().toSize();
    if (size.width() <= 0 || size.height() <= 0)
        return;
    m_size = size;
    if (debugLayout())
        qInfo("ARMZOOM view size %dx%d zoom %.2f", size.width(), size.height(), m_zoom);
    resizeToplevel();
}

void ArmWebView::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemVisibleHasChanged)
        updateMapping();
    else if (change == ItemDevicePixelRatioHasChanged) {
        updateScale();
        Q_EMIT screenScaleChanged();
    }
}

QScreen* ArmWebView::toplevelScreen() const
{
    return window() ? window()->screen() : QGuiApplication::primaryScreen();
}

void ArmWebView::updateScale()
{
    // При дробном масштабе экрана (1,25 в Plasma) страница должна рисоваться
    // в физических пикселях: WebKit умножает размер буфера на масштаб
    // окна, а сцена Qt выводит его в логический прямоугольник без
    // растяжения. Иначе текст размывается.
    auto* view = wpeView();
    QQuickWindow* win = window();
    if (!view || !win)
        return;
    // С учётом масштаба сайта (applyZoom).
    const double scale = win->effectiveDevicePixelRatio() * m_zoom;
    auto* toplevel = wpe_view_get_toplevel(WPE_VIEW(view));
    if (toplevel && scale > 0 && !qFuzzyCompare(wpe_toplevel_get_scale(toplevel), scale))
        wpe_toplevel_scale_changed(toplevel, scale);
}

void ArmWebView::hostScheduleUpdate()
{
    // Может вызываться из обработчиков GLib в главном потоке.
    QMetaObject::invokeMethod(this, &QQuickItem::update, Qt::QueuedConnection);
}

void ArmWebView::hostSetCursor(const QCursor& cursor)
{
    setCursor(cursor);
}

QSGNode* ArmWebView::updatePaintNode(QSGNode* node, UpdatePaintNodeData*)
{
    auto* view = wpeView();
    if (!view || !m_renderingInitialized || !m_active) {
        delete node;
        return nullptr;
    }

    auto* textureNode = static_cast<QSGSimpleTextureNode*>(node);
    GErrorPtr error;
    // Буфер страницы — в физических пикселях (см. updateScale).
    const double dpr = window() ? window()->effectiveDevicePixelRatio() : 1.0;
    const QSize pixelSize(qRound(m_size.width() * dpr), qRound(m_size.height() * dpr));
    QSGTexture* texture = arm_view_qt_render_buffer_to_texture(view, pixelSize, error.out());
    if (!texture)
        return textureNode;

    if (!textureNode) {
        textureNode = new QSGSimpleTextureNode;
        textureNode->setOwnsTexture(true);
    }
    textureNode->setTexture(texture);
    textureNode->setRect(boundingRect());
    QMetaObject::invokeMethod(this, &ArmWebView::didUpdateScene, Qt::QueuedConnection);
    return textureNode;
}

void ArmWebView::didUpdateScene()
{
    if (auto* view = wpeView())
        arm_view_qt_did_update_scene(view);
}

void ArmWebView::invalidateSceneGraph()
{
    // Вызывается в потоке отрисовки, когда Qt уничтожает GL-контекст.
    if (auto* view = wpeView())
        arm_view_qt_invalidate_rendering(view);
    m_renderingInitialized = false;
}

void ArmWebView::updateToplevelState()
{
    auto* view = wpeView();
    if (!view || !window())
        return;
    auto* toplevel = wpe_view_get_toplevel(WPE_VIEW(view));
    if (!toplevel)
        return;
    uint32_t state = WPE_TOPLEVEL_STATE_NONE;
    const auto states = window()->windowStates();
    if (states & Qt::WindowMaximized)
        state |= WPE_TOPLEVEL_STATE_MAXIMIZED;
    if (states & Qt::WindowFullScreen)
        state |= WPE_TOPLEVEL_STATE_FULLSCREEN;
    const bool foreground = window()->isActive() && m_active;
    if (foreground)
        state |= WPE_TOPLEVEL_STATE_ACTIVE;
    wpe_toplevel_state_changed(toplevel, static_cast<WPEToplevelState>(state));

    // Страница в фокусе, пока её вкладка выбрана и окно браузера активно, как
    // в Firefox при обычной работе. Раньше фокус странице давал только фокус
    // клавиатуры Qt: после щелчка по кнопке закладки или вкладки он оставался
    // на кнопке, document.hasFocus() был false, и eXpress не показывал QR-код
    // до щелчка по странице. Клавиши всё равно получает только элемент с
    // фокусом Qt, поэтому ввод в адресную строку на страницу не попадает.
    if (foreground != m_pageFocused) {
        m_pageFocused = foreground;
        if (foreground)
            wpe_view_focus_in(WPE_VIEW(view));
        else
            wpe_view_focus_out(WPE_VIEW(view));
    }
}

bool ArmWebView::toplevelSetFullscreen(bool fullscreen)
{
    Q_EMIT fullscreenRequested(fullscreen);
    return true;
}

// --- Ввод -------------------------------------------------------------------

void ArmWebView::mousePressEvent(QMouseEvent* event)
{
    m_lastPressPos = event->position();
    if (auto* view = wpeView()) {
        forceActiveFocus(Qt::MouseFocusReason);
        arm_view_qt_dispatch_mouse_press(view, event);
    }
}

void ArmWebView::mouseMoveEvent(QMouseEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_mouse_move(view, event);
}

void ArmWebView::mouseReleaseEvent(QMouseEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_mouse_release(view, event);
}

void ArmWebView::hoverEnterEvent(QHoverEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_hover_enter(view, event);
}

void ArmWebView::hoverLeaveEvent(QHoverEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_hover_leave(view, event);
}

void ArmWebView::hoverMoveEvent(QHoverEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_hover_move(view, event);
}

void ArmWebView::wheelEvent(QWheelEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_wheel(view, event);
}

void ArmWebView::keyPressEvent(QKeyEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_key_press(view, event);
}

void ArmWebView::keyReleaseEvent(QKeyEvent* event)
{
    if (auto* view = wpeView())
        arm_view_qt_dispatch_key_release(view, event);
}

void ArmWebView::touchEvent(QTouchEvent* event)
{
    if (auto* view = wpeView()) {
        forceActiveFocus(Qt::MouseFocusReason);
        arm_view_qt_dispatch_touch(view, event);
    }
}

void ArmWebView::focusInEvent(QFocusEvent*)
{
    // Фокус страницы определяется вкладкой и окном (updateToplevelState).
    updateToplevelState();
}

void ArmWebView::focusOutEvent(QFocusEvent*)
{
    updateToplevelState();
}

// --- Сигналы WebKit ---------------------------------------------------------

void ArmWebView::onNotifyUri(ArmWebView* self)
{
    Q_EMIT self->urlChanged();
}

void ArmWebView::onNotifyTitle(ArmWebView* self)
{
    Q_EMIT self->titleChanged();
}

void ArmWebView::onNotifyProgress(ArmWebView* self)
{
    Q_EMIT self->loadProgressChanged();
}

void ArmWebView::onNotifyLoading(ArmWebView* self)
{
    Q_EMIT self->loadingChanged();
}

void ArmWebView::onNotifyAudio(ArmWebView* self)
{
    Q_EMIT self->playingAudioChanged();
}

void ArmWebView::onNotifyMuted(ArmWebView* self)
{
    Q_EMIT self->mutedChanged();
}

void ArmWebView::onNotifyZoom(ArmWebView* self)
{
    Q_EMIT self->zoomFactorChanged();
}

void ArmWebView::onLoadChanged(WebKitWebView* webView, WebKitLoadEvent event, ArmWebView* self)
{
    // Фильтр рекламы включается или снимается до загрузки ресурсов страницы
    // (сайт может быть в списке исключений).
    if (event == WEBKIT_LOAD_STARTED || event == WEBKIT_LOAD_REDIRECTED) {
        const char* uri = webkit_web_view_get_uri(webView);
        AdBlocker::instance()->applyForUrl(webkit_web_view_get_user_content_manager(webView),
            QUrl(QString::fromUtf8(uri ? uri : "")));
    }
    // Масштаб нового сайта задаётся при решении о переходе (onDecidePolicy),
    // в том числе для перенаправлений. Здесь — только проверка после
    // показа страницы. В начале загрузки (LOAD_STARTED) адрес вида ещё
    // старый: применение масштаба там возвращало масштаб прошлого сайта,
    // новая страница раскладывалась в нём и потом перестраивалась, а VK
    // WorkSpace оставался с белыми полями справа и снизу.
    if (event == WEBKIT_LOAD_COMMITTED) {
        self->m_pageShown = true;
        self->applySiteZoom();
        // Показана другая страница: предупреждение о сертификате больше не
        // относится к ней. Заглушка самого предупреждения имеет адрес сайта.
        if (!self->m_certError.isEmpty()
            && self->m_certError.value(QStringLiteral("url")).toString() != QString::fromUtf8(webkit_web_view_get_uri(webView)))
            self->clearCertificateError();
        self->updateInsecure();
    }
    if (event == WEBKIT_LOAD_COMMITTED || event == WEBKIT_LOAD_FINISHED)
        Q_EMIT self->historyChanged();
}

gboolean ArmWebView::onLoadFailed(WebKitWebView* webView, WebKitLoadEvent, const char* uri, GError* error, ArmWebView* self)
{
    // Переход отменён или стал загрузкой файла: масштаб, заданный заранее
    // для нового сайта (onDecidePolicy), возвращаем текущему.
    self->applySiteZoom();
    if (!g_error_matches(error, WEBKIT_NETWORK_ERROR, WEBKIT_NETWORK_ERROR_CANCELLED))
        Q_EMIT self->loadFailed(QUrl(QString::fromUtf8(uri)), QString::fromUtf8(error->message));
    return FALSE; // показать стандартную страницу ошибки WebKit
}

namespace {

// Поле различающегося имени вида "CN=zakupki.gov.ru,O=…" (RFC 4514):
// запятые внутри значения экранированы обратной косой чертой.
QString dnField(const char* dn, const QString& key)
{
    const QString s = QString::fromUtf8(dn ? dn : "");
    QStringList parts;
    QString cur;
    for (int i = 0; i < s.size(); ++i) {
        if (s[i] == u'\\' && i + 1 < s.size()) {
            cur += s[++i];
        } else if (s[i] == u',') {
            parts << cur.trimmed();
            cur.clear();
        } else {
            cur += s[i];
        }
    }
    parts << cur.trimmed();
    for (const QString& part : parts) {
        const int eq = part.indexOf(u'=');
        if (eq > 0 && part.left(eq).trimmed().compare(key, Qt::CaseInsensitive) == 0)
            return part.mid(eq + 1).trimmed();
    }
    return {};
}

QString certificateName(const char* dn)
{
    const QString cn = dnField(dn, QStringLiteral("CN"));
    const QString org = dnField(dn, QStringLiteral("O"));
    if (cn.isEmpty())
        return org.isEmpty() ? QString::fromUtf8(dn ? dn : "") : org;
    return org.isEmpty() || org == cn ? cn : cn + QStringLiteral(" (") + org + u')';
}

QString certificateDate(GDateTime* dt)
{
    if (!dt)
        return {};
    const QDateTime t = QDateTime::fromSecsSinceEpoch(g_date_time_to_unix(dt));
    g_date_time_unref(dt);
    return QLocale().toString(t.date(), QStringLiteral("d MMMM yyyy"));
}

QStringList certificateProblems(GTlsCertificateFlags errors)
{
    QStringList list;
    if (errors & G_TLS_CERTIFICATE_UNKNOWN_CA)
        list << QStringLiteral("Сертификат выдан центром сертификации, которому система не доверяет.");
    if (errors & G_TLS_CERTIFICATE_BAD_IDENTITY)
        list << QStringLiteral("Сертификат выдан для другого сайта.");
    if (errors & G_TLS_CERTIFICATE_NOT_ACTIVATED)
        list << QStringLiteral("Срок действия сертификата ещё не начался. Проверьте дату и время в системе.");
    if (errors & G_TLS_CERTIFICATE_EXPIRED)
        list << QStringLiteral("Срок действия сертификата истёк.");
    if (errors & G_TLS_CERTIFICATE_REVOKED)
        list << QStringLiteral("Сертификат отозван выдавшим его центром.");
    if (errors & G_TLS_CERTIFICATE_INSECURE)
        list << QStringLiteral("Сертификат использует ненадёжный алгоритм.");
    if (list.isEmpty() || (errors & G_TLS_CERTIFICATE_GENERIC_ERROR))
        list << QStringLiteral("Сертификат не удалось проверить.");
    return list;
}

} // namespace

gboolean ArmWebView::onLoadFailedWithTlsErrors(WebKitWebView* webView, const char* uri, GTlsCertificate* certificate, GTlsCertificateFlags errors, ArmWebView* self)
{
    self->applySiteZoom();
    const QUrl url(QString::fromUtf8(uri));
    g_autofree char* subject = g_tls_certificate_get_subject_name(certificate);
    g_autofree char* issuer = g_tls_certificate_get_issuer_name(certificate);
    const QString issuerName = certificateName(issuer);

    QVariantMap e;
    e[QStringLiteral("url")] = QString::fromUtf8(uri);
    e[QStringLiteral("host")] = url.host();
    e[QStringLiteral("problems")] = certificateProblems(errors);
    e[QStringLiteral("subject")] = certificateName(subject);
    e[QStringLiteral("issuer")] = issuerName;
    e[QStringLiteral("validFrom")] = certificateDate(g_tls_certificate_get_not_valid_before(certificate));
    e[QStringLiteral("validTo")] = certificateDate(g_tls_certificate_get_not_valid_after(certificate));
    // Государственные сайты (zakupki.gov.ru, gosuslugi и др.) подписаны
    // центром сертификации Минцифры, которого нет в списке Mozilla.
    e[QStringLiteral("russianRoot")] = (errors & G_TLS_CERTIFICATE_UNKNOWN_CA)
        && issuerName.contains(QStringLiteral("Russian Trusted"), Qt::CaseInsensitive);

    self->m_certErrorCertificate = certificate;
    self->m_certErrorHost = url.host(QUrl::FullyEncoded);
    self->m_certError = e;
    qInfo("armbrowser: ошибка сертификата %s (флаги 0x%x)", qPrintable(url.host()), unsigned(errors));

    // Пустая страница с адресом сайта под предупреждением: адрес остаётся в
    // строке, «Назад» ведёт на прошлую страницу, а F5 повторяет попытку.
    webkit_web_view_load_alternate_html(webView,
        "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><meta name=\"color-scheme\" content=\"light dark\"><title>Соединение не защищено</title></head><body></body></html>",
        uri, nullptr);
    Q_EMIT self->certificateErrorChanged();
    return TRUE; // своё предупреждение вместо страницы ошибки WebKit
}

void ArmWebView::clearCertificateError()
{
    if (m_certError.isEmpty())
        return;
    m_certError.clear();
    m_certErrorCertificate = nullptr;
    m_certErrorHost.clear();
    Q_EMIT certificateErrorChanged();
}

void ArmWebView::updateInsecure()
{
    GTlsCertificate* certificate = nullptr;
    GTlsCertificateFlags errors = GTlsCertificateFlags(0);
    const bool insecure = m_webView.get()
        && webkit_web_view_get_tls_info(m_webView.get(), &certificate, &errors)
        && certificate && errors != 0;
    if (insecure == m_insecure)
        return;
    m_insecure = insecure;
    Q_EMIT insecureChanged();
}

void ArmWebView::proceedDespiteCertificate()
{
    if (m_certError.isEmpty() || !m_certErrorCertificate.get() || !m_webView.get())
        return;
    // Исключение действует для этого сертификата и узла до закрытия
    // браузера — как временное исключение в Firefox.
    webkit_network_session_allow_tls_certificate_for_host(
        webkit_web_view_get_network_session(m_webView.get()),
        m_certErrorCertificate.get(), m_certErrorHost.toUtf8().constData());
    const QByteArray uri = m_certError.value(QStringLiteral("url")).toString().toUtf8();
    clearCertificateError();
    webkit_web_view_load_uri(m_webView.get(), uri.constData());
}

WebKitWebView* ArmWebView::onCreate(WebKitWebView* webView, WebKitNavigationAction* action, ArmWebView* self)
{
    if (qEnvironmentVariableIntValue("ARMBROWSER_DEBUG_CONSOLE") == 1)
        qInfo("armbrowser: новое окно со страницы %s, по действию пользователя: %s", qPrintable(self->url().host()),
            webkit_navigation_action_is_user_gesture(action) ? "да" : "нет");
    WebKitWebView* newView = WebEngine::instance()->createRelatedWebView(webView);
    if (!newView)
        return nullptr;
    // Ссылкой владеет WebViewHandle, а затем ArmWebView новой вкладки.
    auto* handle = new WebViewHandle(newView);
    QQmlEngine::setObjectOwnership(handle, QQmlEngine::JavaScriptOwnership);
    Q_EMIT self->newWindowRequested(handle);
    return newView;
}

void ArmWebView::onReadyToShow(WebKitWebView*, ArmWebView* self)
{
    Q_EMIT self->readyToShow();
}

void ArmWebView::onClose(WebKitWebView*, ArmWebView* self)
{
    Q_EMIT self->closeRequested();
}

gboolean ArmWebView::onScriptDialog(WebKitWebView*, WebKitScriptDialog* dialog, ArmWebView* self)
{
    auto* request = new ScriptDialogRequest(dialog, self);
    Q_EMIT self->scriptDialogRequested(request);
    return TRUE;
}

gboolean ArmWebView::onFileChooser(WebKitWebView*, WebKitFileChooserRequest* request, ArmWebView* self)
{
    auto* wrapper = new FileChooserRequest(request, self);
    Q_EMIT self->fileChooserRequested(wrapper);
    return TRUE;
}

void ArmWebView::onMouseTargetChanged(WebKitWebView*, WebKitHitTestResult* hit, guint, ArmWebView* self)
{
    QString link;
    if (webkit_hit_test_result_context_is_link(hit))
        link = QString::fromUtf8(webkit_hit_test_result_get_link_uri(hit));
    if (link != self->m_hoveredLink) {
        self->m_hoveredLink = link;
        Q_EMIT self->hoveredLinkChanged();
    }
}

void ArmWebView::onWebProcessTerminated(WebKitWebView*, WebKitWebProcessTerminationReason reason, ArmWebView* self)
{
    QString text;
    switch (reason) {
    case WEBKIT_WEB_PROCESS_CRASHED:
        text = QStringLiteral("crashed");
        break;
    case WEBKIT_WEB_PROCESS_EXCEEDED_MEMORY_LIMIT:
        text = QStringLiteral("memory-limit");
        break;
    case WEBKIT_WEB_PROCESS_TERMINATED_BY_API:
        text = QStringLiteral("terminated");
        break;
    }
    Q_EMIT self->webProcessTerminated(text);
}

gboolean ArmWebView::onUserMessage(WebKitWebView*, WebKitUserMessage* message, ArmWebView* self)
{
    if (g_strcmp0(webkit_user_message_get_name(message), "armbrowser:process") != 0)
        return FALSE;
    GVariant* params = webkit_user_message_get_parameters(message);
    if (!params || !g_variant_is_of_type(params, G_VARIANT_TYPE("(ut)")))
        return TRUE;
    guint32 pid = 0;
    guint64 start = 0;
    g_variant_get(params, "(ut)", &pid, &start);
    Q_EMIT self->webProcessReported(pid, start);
    return TRUE;
}

void ArmWebView::onNotifyCapture(ArmWebView* self)
{
    Q_EMIT self->capturingMediaChanged();
}

gboolean ArmWebView::onPermissionRequest(WebKitWebView* webView, WebKitPermissionRequest* request, ArmWebView* self)
{
    const char* uri = webkit_web_view_get_uri(webView);
    const QString site = SitePermissions::siteFor(QUrl(QString::fromUtf8(uri ? uri : "")));
    auto* permissions = SitePermissions::instance();

    // Названия камер и микрофонов (enumerateDevices) — только сайтам,
    // которым уже разрешён захват, как в Firefox.
    if (WEBKIT_IS_DEVICE_INFO_PERMISSION_REQUEST(request)) {
        if (permissions->anyAllowed(site))
            webkit_permission_request_allow(request);
        else
            webkit_permission_request_deny(request);
        return TRUE;
    }

    if (!WEBKIT_IS_USER_MEDIA_PERMISSION_REQUEST(request) || site.isEmpty())
        return FALSE; // остальное (геолокация, уведомления...) WebKit отклоняет сам

    auto* wrapper = new PermissionRequest(request, site, self);
    // Решение уже запомнено: спрашивать не нужно.
    QList<SitePermissions::Decision> decisions;
    if (wrapper->camera())
        decisions << permissions->decision(site, QStringLiteral("camera"));
    if (wrapper->microphone())
        decisions << permissions->decision(site, QStringLiteral("microphone"));
    if (wrapper->display())
        decisions << permissions->decision(site, QStringLiteral("display"));
    if (decisions.contains(SitePermissions::Deny)) {
        wrapper->deny(false);
        return TRUE;
    }
    if (!decisions.isEmpty() && !decisions.contains(SitePermissions::Ask)) {
        wrapper->allow(false);
        return TRUE;
    }
    QQmlEngine::setObjectOwnership(wrapper, QQmlEngine::CppOwnership);
    Q_EMIT self->permissionRequested(wrapper);
    return TRUE;
}

gboolean ArmWebView::onDecidePolicy(WebKitWebView* webView, WebKitPolicyDecision* decision, WebKitPolicyDecisionType type, ArmWebView* self)
{
    if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
        // PDF движок показать не может и скачивает. Если сайт хотел его
        // показать (нет Content-Disposition: attachment), открываем своё окно
        // просмотра с печатью — как встроенный просмотр PDF в Firefox.
        auto* response = WEBKIT_RESPONSE_POLICY_DECISION(decision);
        WebKitURIResponse* r = webkit_response_policy_decision_get_response(response);
        const char* mime = webkit_uri_response_get_mime_type(r);
        bool attachment = false;
        if (SoupMessageHeaders* headers = webkit_uri_response_get_http_headers(r)) {
            char* disposition = nullptr;
            if (soup_message_headers_get_content_disposition(headers, &disposition, nullptr)) {
                attachment = g_ascii_strcasecmp(disposition, "attachment") == 0;
                g_free(disposition);
            }
        }
        // Для разбора загрузок с сайтов (печать в документах и т. п.) — без
        // пути и параметров адреса.
        if (!webkit_response_policy_decision_is_mime_type_supported(response)) {
            qInfo("armbrowser: ответ не для показа: %s, тип %s%s, %s", qPrintable(UrlUtils::originForLog(QString::fromUtf8(webkit_uri_response_get_uri(r)))),
                mime ? mime : "-", attachment ? ", вложение" : "",
                webkit_response_policy_decision_is_main_frame_main_resource(response) ? "страница" : "фрейм");
        }
        if (g_strcmp0(mime, "application/pdf") != 0 && g_strcmp0(mime, "application/x-pdf") != 0)
            return FALSE;
        const QString uri = QString::fromUtf8(webkit_uri_response_get_uri(r));
        const bool subframe = !webkit_response_policy_decision_is_main_frame_main_resource(response);
        // Google Документы и Таблицы печатают для Firefox так: загружают PDF
        // (с Content-Disposition: attachment) в скрытый фрейм, а Firefox
        // показывает PDF-вложения в своём просмотрщике, а не скачивает, и
        // печатает его. Для таких сайтов PDF во фрейме — печать, а не загрузка.
        if (attachment && !(subframe && isPrintFrameSite(self->url().host())))
            return FALSE; // явная загрузка файла
        if (attachment)
            qInfo("armbrowser: PDF-вложение во фрейме %s — в окно просмотра для печати", qPrintable(self->url().host()));
        self->m_pdfViews.insert(uri, subframe);
        if (subframe)
            self->m_lastFramePdfMs = QDateTime::currentMSecsSinceEpoch();
        webkit_policy_decision_download(decision);
        return TRUE;
    }
    if (type != WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION)
        return FALSE;
    auto* navigation = WEBKIT_NAVIGATION_POLICY_DECISION(decision);
    WebKitNavigationAction* action = webkit_navigation_policy_decision_get_navigation_action(navigation);
    WebKitURIRequest* request = webkit_navigation_action_get_request(action);
    const QUrl url(QString::fromUtf8(webkit_uri_request_get_uri(request)));
    const guint button = webkit_navigation_action_get_mouse_button(action);
    const guint modifiers = webkit_navigation_action_get_modifiers(action);
    const bool ctrl = modifiers & WPE_MODIFIER_KEYBOARD_CONTROL;
    const bool newTab = webkit_navigation_action_get_navigation_type(action) == WEBKIT_NAVIGATION_TYPE_LINK_CLICKED
        && (button == 2 || (button == 1 && ctrl));
    if (!newTab) {
        // Масштаб нового сайта — до создания его страницы. Переход на другой
        // сайт загружается в новом процессе, и тот получает масштаб в момент
        // создания; если задать его позже (в начале загрузки), документ
        // раскладывался в масштабе прошлого сайта и исправлялся потом, по
        // событию resize, а VK WorkSpace и другие оставались с белыми полями.
        if (webkit_navigation_action_is_main_frame(action))
            self->applyZoomFor(url, "navigation");
        // Автовоспроизведение — по настройке сайта, на который идёт переход.
        // Действует правило главного документа; переходы во фреймах его не
        // меняют.
        WebKitAutoplayPolicy autoplay = WEBKIT_AUTOPLAY_ALLOW_WITHOUT_SOUND;
        switch (SitePermissions::instance()->autoplay(url)) {
        case SitePermissions::AutoplayAllow:
            autoplay = WEBKIT_AUTOPLAY_ALLOW;
            break;
        case SitePermissions::AutoplayDeny:
            autoplay = WEBKIT_AUTOPLAY_DENY;
            break;
        default:
            break;
        }
        WebKitWebsitePolicies* policies = nullptr;
        // «Представление для сайтов»: строка браузера для документа — силами
        // движка. Тогда её видят и заголовки запросов, и navigator.userAgent,
        // и воркеры страницы, и её service worker (он получает строку от
        // документа). Раньше строка подменялась только в заголовках запросов
        // страницы и в navigator страницы, а service worker и воркеры
        // представлялись «WebKit на Linux» — Ozon видел у одного посетителя
        // два разных браузера и блокировал (инцидент fab_ при прокрутке).
        const QString agent = webkit_navigation_action_is_main_frame(action)
            ? SiteIdentity::instance()->userAgentForHost(url.host())
            : QString();
        if (!agent.isEmpty())
            policies = webkit_website_policies_new_with_policies("autoplay", autoplay, "custom-user-agent", agent.toUtf8().constData(), nullptr);
        else
            policies = webkit_website_policies_new_with_policies("autoplay", autoplay, nullptr);
        webkit_policy_decision_use_with_policies(decision, policies);
        g_object_unref(policies);
        return TRUE;
    }
    webkit_policy_decision_ignore(decision);
    // Как в других браузерах: в фоне, а с Shift — сразу на переднем плане.
    Q_EMIT self->openInNewTabRequested(url, !(modifiers & WPE_MODIFIER_KEYBOARD_SHIFT));
    return TRUE;
}

void ArmWebView::executeEditingCommand(const QString& command)
{
    if (!m_webView)
        return;
    static const QHash<QString, const char*> commands {
        { QStringLiteral("Cut"), WEBKIT_EDITING_COMMAND_CUT },
        { QStringLiteral("Copy"), WEBKIT_EDITING_COMMAND_COPY },
        { QStringLiteral("Paste"), WEBKIT_EDITING_COMMAND_PASTE },
        { QStringLiteral("SelectAll"), WEBKIT_EDITING_COMMAND_SELECT_ALL },
        { QStringLiteral("Undo"), WEBKIT_EDITING_COMMAND_UNDO },
        { QStringLiteral("Redo"), WEBKIT_EDITING_COMMAND_REDO },
    };
    if (const char* name = commands.value(command))
        webkit_web_view_execute_editing_command(m_webView.get(), name);
}

void ArmWebView::download(const QUrl& url)
{
    if (!m_webView || url.isEmpty())
        return;
    // Загрузку подхватывает DownloadModel через сигнал сетевой сессии.
    GRef<WebKitDownload> download = GRef<WebKitDownload>::adopt(
        webkit_web_view_download_uri(m_webView.get(), url.toString(QUrl::FullyEncoded).toUtf8().constData()));
}

gboolean ArmWebView::onContextMenu(WebKitWebView*, WebKitContextMenu* menu, WebKitHitTestResult* hit, ArmWebView* self)
{
    // Страница показала своё меню (contextmenu + preventDefault — Telegram,
    // MAX, eXpress). WebKit всё равно присылает этот сигнал, если перед этим
    // было обычное меню: данные прошлого щелчка в ContextMenuController не
    // сбрасываются, и WebContextMenu::show() отправляет пустое меню. Своё
    // меню WebKit без пунктов не бывает, поэтому пустое — признак того, что
    // меню уже показала страница.
    if (!menu || webkit_context_menu_get_n_items(menu) == 0) {
        self->m_lastPressPos = QPointF(-1, -1);
        return TRUE;
    }
    // Меню рисует QML (Kirigami), стандартное меню WebKit не показываем.
    QPointF pos = self->m_lastPressPos;
    if (pos.x() < 0 || !self->contains(pos))
        pos = QPointF(self->width() / 2, self->height() / 3);
    auto str = [](const char* s) { return s ? QString::fromUtf8(s) : QString(); };
    QVariantMap info {
        { QStringLiteral("x"), pos.x() },
        { QStringLiteral("y"), pos.y() },
        { QStringLiteral("link"), webkit_hit_test_result_context_is_link(hit) ? str(webkit_hit_test_result_get_link_uri(hit)) : QString() },
        { QStringLiteral("linkText"), str(webkit_hit_test_result_get_link_label(hit)) },
        { QStringLiteral("image"), webkit_hit_test_result_context_is_image(hit) ? str(webkit_hit_test_result_get_image_uri(hit)) : QString() },
        { QStringLiteral("media"), webkit_hit_test_result_context_is_media(hit) ? str(webkit_hit_test_result_get_media_uri(hit)) : QString() },
        { QStringLiteral("editable"), bool(webkit_hit_test_result_context_is_editable(hit)) },
        { QStringLiteral("selection"), bool(webkit_hit_test_result_context_is_selection(hit)) },
    };
    self->m_lastPressPos = QPointF(-1, -1);
    Q_EMIT self->contextMenuRequested(info);
    return TRUE;
}

bool ArmWebView::takePdfView(const QString& uri, bool* subframe)
{
    auto it = m_pdfViews.find(uri);
    // После перенаправлений адрес загрузки может отличаться от адреса ответа:
    // если ждём один PDF, это он.
    if (it == m_pdfViews.end() && m_pdfViews.size() == 1)
        it = m_pdfViews.begin();
    if (it == m_pdfViews.end())
        return false;
    if (subframe)
        *subframe = it.value();
    m_pdfViews.erase(it);
    return true;
}

ArmWebView* ArmWebView::fromWebView(WebKitWebView* webView)
{
    return webView ? static_cast<ArmWebView*>(g_object_get_data(G_OBJECT(webView), "armbrowser-view")) : nullptr;
}

void ArmWebView::downloadStarted()
{
    // Как в Firefox: вкладка, открытая только ради скачивания (ссылка с
    // target="_blank", window.open, щелчок колёсиком), так и не показала
    // страницу — закрываем её, загрузка видна в «Загрузках».
    if (!m_pageShown)
        Q_EMIT downloadOnlyTab();
}
