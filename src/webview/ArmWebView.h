// SPDX-License-Identifier: BSD-2-Clause
// Основано на Source/WebKit/UIProcess/API/wpe/qt6/WPEQtView.* из WPE WebKit
// (Copyright (C) 2024 Igalia S.L., BSD-2-Clause). Переработано для браузера:
// связанные окна, скрытие фоновых вкладок, полноэкранный режим, диалоги.
#pragma once

#include "ArmDisplayQt.h"
#include "ArmViewQt.h"
#include "GRef.h"

#include <QHash>
#include <QTimer>
#include <QSet>
#include <QJSValue>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QUrl>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <wpe/webkit.h>

// Веб-вид, созданный движком для window.open до того, как QML успел
// создать для него вкладку. Передаётся в ArmWebView.adopt.
class WebViewHandle : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by ArmWebView")
public:
    explicit WebViewHandle(WebKitWebView* view, QObject* parent = nullptr)
        : QObject(parent)
        , m_view(GRef<WebKitWebView>::adopt(view)) { }
    GRef<WebKitWebView> take() { return std::move(m_view); }

private:
    GRef<WebKitWebView> m_view;
};

// alert() / confirm() / prompt() / onbeforeunload.
class ScriptDialogRequest : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by ArmWebView")
    Q_PROPERTY(Kind kind READ kind CONSTANT)
    Q_PROPERTY(QString message READ message CONSTANT)
    Q_PROPERTY(QString defaultText READ defaultText CONSTANT)
public:
    enum Kind { Alert, Confirm, Prompt, BeforeUnload };
    Q_ENUM(Kind)

    ScriptDialogRequest(WebKitScriptDialog*, QObject* parent);
    ~ScriptDialogRequest() override;

    Kind kind() const;
    QString message() const;
    QString defaultText() const;

    Q_INVOKABLE void accept(const QString& text = QString());
    Q_INVOKABLE void reject();

private:
    void finish();
    WebKitScriptDialog* m_dialog;
};

// <input type="file">.
class FileChooserRequest : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by ArmWebView")
    Q_PROPERTY(bool multiple READ multiple CONSTANT)
    Q_PROPERTY(QStringList nameFilters READ nameFilters CONSTANT)
public:
    FileChooserRequest(WebKitFileChooserRequest*, QObject* parent);
    ~FileChooserRequest() override;

    bool multiple() const;
    QStringList nameFilters() const;

    Q_INVOKABLE void select(const QList<QUrl>& files);
    Q_INVOKABLE void cancel();

private:
    GRef<WebKitFileChooserRequest> m_request;
    bool m_done = false;
};

// Сайт просит доступ к камере, микрофону или экрану. Решение принимает
// пользователь в QML; без решения запрос отклоняется.
class PermissionRequest : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Created by ArmWebView")
    Q_PROPERTY(QString site READ site CONSTANT)
    Q_PROPERTY(bool camera READ camera CONSTANT)
    Q_PROPERTY(bool microphone READ microphone CONSTANT)
    Q_PROPERTY(bool display READ display CONSTANT)
public:
    PermissionRequest(WebKitPermissionRequest*, const QString& site, QObject* parent);
    ~PermissionRequest() override;

    QString site() const { return m_site; }
    bool camera() const { return m_camera; }
    bool microphone() const { return m_microphone; }
    bool display() const { return m_display; }

    // remember — запомнить решение для сайта.
    Q_INVOKABLE void allow(bool remember);
    Q_INVOKABLE void deny(bool remember);

Q_SIGNALS:
    // Запрос снят: решён, страница ушла или вкладку закрыли.
    void finished();

private:
    void finish(bool allow, bool remember);
    GRef<WebKitPermissionRequest> m_request;
    QString m_site;
    bool m_camera = false;
    bool m_microphone = false;
    bool m_display = false;
};

class ArmWebView : public QQuickItem, public ArmViewHost, public ArmToplevelClient {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QUrl url READ url WRITE setUrl NOTIFY urlChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(bool loading READ isLoading NOTIFY loadingChanged)
    Q_PROPERTY(int loadProgress READ loadProgress NOTIFY loadProgressChanged)
    Q_PROPERTY(bool canGoBack READ canGoBack NOTIFY historyChanged)
    Q_PROPERTY(bool canGoForward READ canGoForward NOTIFY historyChanged)
    Q_PROPERTY(bool playingAudio READ isPlayingAudio NOTIFY playingAudioChanged)
    Q_PROPERTY(bool muted READ isMuted WRITE setMuted NOTIFY mutedChanged)
    Q_PROPERTY(QString hoveredLink READ hoveredLink NOTIFY hoveredLinkChanged)
    Q_PROPERTY(double zoomFactor READ zoomFactor WRITE setZoomFactor NOTIFY zoomFactorChanged)
    // Масштаб окна в Plasma (1,25 при 125 %). Screen.devicePixelRatio в QML
    // на Wayland с дробным масштабом даёт округлённое целое (2), поэтому
    // берём фактический масштаб окна.
    Q_PROPERTY(double screenScale READ screenScale NOTIFY screenScaleChanged)
    // Вкладка показана пользователю. Скрытая вкладка снимается с экрана
    // (WebKit останавливает анимации и замедляет таймеры) и отдаёт буферы GPU.
    Q_PROPERTY(bool active READ isActive WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(WebViewHandle* adopt READ adoptHandle WRITE setAdoptHandle)
    Q_PROPERTY(bool webViewReady READ webViewReady NOTIFY webViewReadyChanged)
    Q_PROPERTY(bool capturingMedia READ isCapturingMedia NOTIFY capturingMediaChanged)
    // Процесс страницы отвечает (WebKit проверяет это сам при обмене
    // сообщениями). false у активной вкладки — страница зависла.
    Q_PROPERTY(bool webProcessResponsive READ isWebProcessResponsive NOTIFY webProcessResponsiveChanged)
    // Страница ответила на проверку — выполнила крохотный скрипт. Признак
    // движка (webProcessResponsive) после заморозки фоновой вкладки может
    // остаться «не отвечает» и тогда, когда страница уже работает.
    Q_PROPERTY(bool pageAnswering READ pageAnswering NOTIFY pageAnsweringChanged)
    // Запросы страницы давно ждут ответа, а ни один ответ не пришёл: похоже,
    // оборвалось соединение с сайтом (сетевой процесс держит «мёртвое»
    // соединение, и все запросы к сайту, F5 и новые вкладки, ждут вечно).
    Q_PROPERTY(bool networkStalled READ isNetworkStalled NOTIFY networkStalledChanged)
    // Ошибка сертификата последнего перехода (пусто — ошибки нет): url, host,
    // problems (список причин), subject, issuer, validFrom, validTo,
    // russianRoot (выдан центром сертификации Минцифры России).
    Q_PROPERTY(QVariantMap certificateError READ certificateError NOTIFY certificateErrorChanged)
    // Открытая страница загружена по HTTPS с непроверенным сертификатом
    // (пользователь сам решил перейти на сайт).
    Q_PROPERTY(bool insecure READ isInsecure NOTIFY insecureChanged)

public:
    // Вкладка по веб-виду WebKit (для загрузок) и уведомление о загрузке.
    static ArmWebView* fromWebView(WebKitWebView*);
    void downloadStarted();
    // Загрузка по адресу uri — PDF, который сайт хотел показать (не
    // «сохранить как»): его открывает окно просмотра. subframe — PDF пришёл во
    // фрейм (так сайты обычно печатают: скрытый iframe и print()).
    bool takePdfView(const QString& uri, bool* subframe);
    explicit ArmWebView(QQuickItem* parent = nullptr);
    ~ArmWebView() override;

    QUrl url() const;
    void setUrl(const QUrl&);
    QString title() const;
    bool isLoading() const;
    int loadProgress() const;
    bool canGoBack() const;
    bool canGoForward() const;
    bool isPlayingAudio() const;
    bool isMuted() const;
    bool isCapturingMedia() const;
    bool isWebProcessResponsive() const;
    bool isNetworkStalled() const { return m_networkStalled; }
    void setMuted(bool);
    QString hoveredLink() const { return m_hoveredLink; }
    double zoomFactor() const;
    double screenScale() const;
    void setZoomFactor(double);
    bool isActive() const { return m_active; }
    void setActive(bool);
    WebViewHandle* adoptHandle() const { return m_adopt; }
    void setAdoptHandle(WebViewHandle*);
    bool webViewReady() const { return m_webView.get(); }
    QVariantMap certificateError() const { return m_certError; }
    bool isInsecure() const { return m_insecure; }

    WebKitWebView* webView() const { return m_webView.get(); }

public Q_SLOTS:
    void goBack();
    void goForward();
    void reload();
    void reloadBypassCache();
    // Завершить зависший процесс страницы и загрузить её заново.
    void restartWebProcess();
    // Проверить, отвечает ли страница: без ответа за timeoutMs —
    // pageAnswering становится false.
    Q_INVOKABLE void probePage(int timeoutMs = 10000);
    // Сайт страницы (зарегистрированный домен: www.ozon.ru → ozon.ru) и
    // удаление его данных — cookies, хранилищ, кэша — с перезагрузкой.
    Q_INVOKABLE QString siteName() const;
    Q_INVOKABLE void clearSiteData();
    bool pageAnswering() const { return m_pageAnswering; }
    // Перезапустить сетевой процесс движка (все соединения браузера) и
    // загрузить эту страницу заново.
    void resetNetwork();
    void stop();
    void loadHtml(const QString& html, const QUrl& baseUrl = QUrl());
    void runJavaScript(const QString& script, const QJSValue& callback = QJSValue());
    // Команды правки: "Cut", "Copy", "Paste", "SelectAll", "Undo", "Redo".
    void executeEditingCommand(const QString& command);
    // Скачать адрес (ссылку, изображение) через менеджер загрузок.
    void download(const QUrl& url);
    // Пользователь решил открыть сайт, несмотря на ошибку сертификата:
    // сертификат принимается для этого узла до закрытия браузера.
    void proceedDespiteCertificate();

Q_SIGNALS:
    void urlChanged();
    void titleChanged();
    void loadingChanged();
    void loadProgressChanged();
    void historyChanged();
    void playingAudioChanged();
    void mutedChanged();
    void hoveredLinkChanged();
    void zoomFactorChanged();
    void screenScaleChanged();
    void activeChanged();
    void webViewReadyChanged();

    void loadFailed(const QUrl& url, const QString& message);
    void certificateErrorChanged();
    void insecureChanged();
    // Страница открыла новое окно (window.open, target=_blank).
    void newWindowRequested(WebViewHandle* handle);
    // Ссылка открыта средней кнопкой или с Ctrl: адрес для новой вкладки.
    // Вкладка создаётся отдельно, через проверку бюджета ресурсов.
    void openInNewTabRequested(const QUrl& url, bool background);
    // Новое окно готово к показу (WebKit::ready-to-show).
    void readyToShow();
    void closeRequested();
    // Первая же загрузка вкладки оказалась скачиванием файла.
    void downloadOnlyTab();
    void fullscreenRequested(bool fullscreen);
    void scriptDialogRequested(ScriptDialogRequest* request);
    void fileChooserRequested(FileChooserRequest* request);
    // Процесс страницы завершился (сбой или превышен лимит памяти).
    void webProcessTerminated(const QString& reason);
    // Расширение веб-процесса сообщило свой PID (внутри пространства имён
    // песочницы) и время запуска; по ним ResourceManager находит процесс.
    void webProcessReported(uint nsPid, quint64 startTime);
    // Изменилось состояние захвата камеры, микрофона или экрана.
    void capturingMediaChanged();
    void webProcessResponsiveChanged();
    void pageAnsweringChanged();
    void siteDataCleared(const QString& site, int records);
    void networkStalledChanged();
    // Страница вызвала window.print() и ждёт; печатает Printing.printView().
    void printRequested();
    // Правый щелчок или клавиша меню. info: x, y, link, linkText, image,
    // media, editable, selection.
    void contextMenuRequested(const QVariantMap& info);
    // Сайт просит доступ к камере, микрофону или экрану (решение ещё не
    // запомнено).
    void permissionRequested(PermissionRequest* request);

protected:
    void componentComplete() override;
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    void itemChange(ItemChange, const ItemChangeData&) override;
    QSGNode* updatePaintNode(QSGNode*, UpdatePaintNodeData*) override;

    void hoverEnterEvent(QHoverEvent*) override;
    void hoverLeaveEvent(QHoverEvent*) override;
    void hoverMoveEvent(QHoverEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void keyReleaseEvent(QKeyEvent*) override;
    void touchEvent(QTouchEvent*) override;
    void focusInEvent(QFocusEvent*) override;
    void focusOutEvent(QFocusEvent*) override;

    // ArmViewHost
    QQuickWindow* hostWindow() const override { return window(); }
    void hostScheduleUpdate() override;
    void hostSetCursor(const QCursor&) override;

    // ArmToplevelClient
    bool toplevelSetFullscreen(bool fullscreen) override;
    QScreen* toplevelScreen() const override;

private Q_SLOTS:
    void onWindowChanged(QQuickWindow*);
    void tryCreateWebView();
    void didUpdateScene();
    void invalidateSceneGraph();
    void updateToplevelState();

private:
    ArmViewQt* wpeView() const;
    void connectSignals();
    void updateMapping();
    void updateScale();
    void applyZoom(double zoom);
    void applyZoomFor(const QUrl& url, const char* reason);
    void applySiteZoom();
    QSize viewSize() const;
    void resizeToplevel();

    static void onNotifyUri(ArmWebView*);
    static void onNotifyTitle(ArmWebView*);
    static void onNotifyProgress(ArmWebView*);
    static void onNotifyLoading(ArmWebView*);
    static void onNotifyAudio(ArmWebView*);
    static void onNotifyMuted(ArmWebView*);
    static void onNotifyZoom(ArmWebView*);
    static void onLoadChanged(WebKitWebView*, WebKitLoadEvent, ArmWebView*);
    static gboolean onLoadFailed(WebKitWebView*, WebKitLoadEvent, const char* uri, GError*, ArmWebView*);
    static gboolean onLoadFailedWithTlsErrors(WebKitWebView*, const char* uri, GTlsCertificate*, GTlsCertificateFlags, ArmWebView*);
    void clearCertificateError();
    void updateInsecure();
    static WebKitWebView* onCreate(WebKitWebView*, WebKitNavigationAction*, ArmWebView*);
    static void onReadyToShow(WebKitWebView*, ArmWebView*);
    static void onClose(WebKitWebView*, ArmWebView*);
    static gboolean onScriptDialog(WebKitWebView*, WebKitScriptDialog*, ArmWebView*);
    static gboolean onFileChooser(WebKitWebView*, WebKitFileChooserRequest*, ArmWebView*);
    static void onMouseTargetChanged(WebKitWebView*, WebKitHitTestResult*, guint, ArmWebView*);
    static void onWebProcessTerminated(WebKitWebView*, WebKitWebProcessTerminationReason, ArmWebView*);
    static gboolean onDecidePolicy(WebKitWebView*, WebKitPolicyDecision*, WebKitPolicyDecisionType, ArmWebView*);
    static gboolean onContextMenu(WebKitWebView*, WebKitContextMenu*, WebKitHitTestResult*, ArmWebView*);
    static gboolean onUserMessage(WebKitWebView*, WebKitUserMessage*, ArmWebView*);
    static void onNotifyCapture(ArmWebView*);
    static gboolean onPermissionRequest(WebKitWebView*, WebKitPermissionRequest*, ArmWebView*);

    GRef<WebKitWebView> m_webView;
    QPointer<WebViewHandle> m_adopt;
    QSize m_size;
    QUrl m_pendingUrl;
    QString m_pendingHtml;
    QUrl m_pendingBaseUrl;
    QString m_hoveredLink;
    QPointF m_lastPressPos { -1, -1 };
    bool m_active = true;
    bool m_pageFocused = false;
    bool m_pageShown = false;
    bool m_insecure = false;
    QHash<QString, bool> m_pdfViews; // адрес PDF для просмотра → во фрейме
    qint64 m_lastFramePdfMs = 0;     // когда PDF из фрейма ушёл в окно просмотра
    // Запросы страницы, ещё не получившие ответа: ресурс → время начала.
    QHash<WebKitWebResource*, qint64> m_waitingResources;
    QSet<WebKitWebResource*> m_trackedResources; // с нашими обработчиками сигналов
    qint64 m_lastNetworkActivityMs = 0;
    bool m_networkStalled = false;
    QTimer* m_stallTimer = nullptr;
    void trackResource(WebKitWebResource*);
    void untrackResource(WebKitWebResource*);
    void checkNetworkStall();
    void openResourcePdfForPrinting(WebKitWebResource*);
    static bool isPrintFrameSite(const QString& host);
    bool m_skipNextPagePrint = false;
    qint64 m_lastResourcePdfMs = 0;
    qint64 m_skipNextPagePrintUntilMs = 0;
    QVariantMap m_certError;
    GRef<GTlsCertificate> m_certErrorCertificate;
    QString m_certErrorHost;
    double m_zoom = 1.0; // масштаб сайта, через масштаб вида (applyZoom)
    bool m_componentComplete = false;
    bool m_renderingInitialized = false;
    bool m_sceneGraphReady = false;
    QMetaObject::Connection m_sceneGraphConnection;
    bool m_pageAnswering = true;
    bool m_probePending = false;
    quint64 m_probeId = 0;
};
